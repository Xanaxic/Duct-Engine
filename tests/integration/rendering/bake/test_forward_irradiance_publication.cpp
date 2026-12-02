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

TEST_F(ForwardRayLightmaps, IrradianceKernelsDistinguishEmptySkyFromDistantClosedWalls) {
    using namespace duct;
    using namespace rhi;
    namespace fg = frame_graph;
    using render_runtime::IrradianceBakeParameters;
    using render_runtime::RayBakeGpuScene;
    using Word = render_runtime::BakeUint4;
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    constexpr float radiance = .25F;
    ASSERT_TRUE(Sky(radiance).IsOk());
    DUCT_ASSERT(setup.context.gpuRuntime, "GPU test context owns the runtime");
    auto& runtime = *setup.context.gpuRuntime;
    auto& device = Device();
    for (const bool enclosed : {false, true}) {
        SCOPED_TRACE(enclosed ? "Closed opaque room" : "Empty sky");
        if (enclosed) {
            const auto box = Box({-4, -4, -4}, {4, 4, 4});
            std::vector<StaticMeshVertex> vertices(box.GetVertices().begin(),
                                                   box.GetVertices().end());
            std::vector<std::uint32_t> indices(box.GetIndices().begin(), box.GetIndices().end());
            for (auto& vertex : vertices) {
                vertex.normal = -vertex.normal;
                vertex.texCoord1 = {};
            }
            for (std::size_t i = 0; i < indices.size(); i += 3)
                std::swap(indices[i + 1], indices[i + 2]);
            // A movable inward shell blocks every probe ray, but is not a Lightmap receiver.
            ASSERT_TRUE(AddMesh(710, MeshResource{std::move(vertices), std::move(indices)}, black,
                                {}, false)
                            .IsOk());
        }
        ecs::World frozenWorld;
        scene::World frozenScene(frozenWorld);
        ASSERT_TRUE(frozenScene.InitializeSnapshotCodecs().IsOk());
        ASSERT_TRUE(scene.scene.CloneTo(frozenScene).IsOk());
        scene::ComputeWorldTransforms(frozenWorld).OnUpdate();
        auto frozen = editor::CollectRayBakeScene(frozenScene, scene.assets, scene.resources,
                                                  render_runtime::kRayBakeProbe);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        for (const bool hardware : {false, true}) {
            SCOPED_TRACE(hardware ? "Inline RayQuery" : "Software BVH");
            ASSERT_TRUE(!hardware || device.GetFeatureProfile().supportsInlineRayQuery);
            const auto rayInput =
                editor::PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false},
                                         hardware ? render_runtime::RayBakeBackend::Hardware
                                                  : render_runtime::RayBakeBackend::Software);
            ASSERT_TRUE(rayInput.IsOk()) << FormatError(rayInput.GetError());
            constexpr std::uint32_t grids = 0, slots = 4, stats = 7, hits = 12;
            constexpr std::uint32_t geom = hits + 3280, energy = geom + 232, paths = energy + 108;
            constexpr std::uint32_t fault = paths + 128, packed = fault + 1;
            std::vector<Word> data(packed + DUCT_PROBE_PACK_WORDS);
            data[grids] = {0, 0, 0, bits(2.598076F)};
            data[grids + 1] = {bits(1.F), bits(1.F), bits(1.F), 0};
            data[grids + 2] = {1, 1, 1, 0};
            data[grids + 3] = {31, 43, 51, 72};
            data[slots] = {0, 13, 0, 0};
            data[slots + 1] = {0, 0, 0, bits(1.F)};
            data[fault][0] = UINT32_MAX;
            const auto bytes = std::as_writable_bytes(std::span{data});
            const auto& input = rayInput.Unwrap();
            const auto run = [&]() -> Result<void> {
                DUCT_TRY_ASSIGN(auto ray, hardware ? RayBakeGpuScene::CreateHardware(
                                                         runtime, *scene.runtime, input.scene,
                                                         input.hardware, bytes.size())
                                                   : RayBakeGpuScene::Create(runtime, input.scene));
                while (!ray->IsHardwarePrepared()) {
                    DUCT_TRY_ASSIGN([[maybe_unused]] const bool prepared,
                                    ray->PrepareHardwareStep());
                }
                constexpr auto usage =
                    BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc;
                DUCT_TRY_ASSIGN(const auto work,
                                device.CreateBuffer({.size = bytes.size(), .usage = usage}));
                DUCT_TRY_ASSIGN(const auto copy,
                                device.CreateBuffer({.size = bytes.size(),
                                                     .usage = BufferUsage::TransferDst,
                                                     .memoryUsage = MemoryUsage::GpuToCpu}));
                DUCT_TRY_ASSIGN(const auto upload,
                                runtime.UploadBuffer({.dst = work, .data = bytes}));
                DUCT_TRY(runtime.ConsumeUpload(upload));
                DUCT_TRY_ASSIGN(const auto program,
                                scene.shaderLibrary->FindVariantStage(
                                    {.shader = {"render_runtime.irradiance_bake"},
                                     .variant = hardware ? "ray_query" : "default",
                                     .entryPoint = {"main"}},
                                    shader::Stage::Compute, kBackend));
                DUCT_TRY_ASSIGN(const auto shader,
                                device.CreateShaderModule({.format = program.bytecode.format,
                                                           .stage = ShaderStage::Compute,
                                                           .bytecode = program.bytecode.bytes,
                                                           .entryPoint = "main"}));
                DUCT_TRY_ASSIGN(const auto bindings,
                                device.CreateBindGroupLayout({.bindings = ray->TraceLayout()}));
                constexpr PushConstantRange push{.stages = ShaderStageMask::Compute,
                                                 .size = DUCT_PROBE_PUSH_BYTES};
                DUCT_TRY_ASSIGN(
                    const auto layout,
                    device.CreatePipelineLayout({.bindGroupLayouts = std::span{&bindings, 1},
                                                 .pushConstantRanges = std::span{&push, 1}}));
                DUCT_TRY_ASSIGN(const auto pipeline,
                                device.CreateComputePipeline(
                                    {.computeShader = shader, .pipelineLayout = layout}));
                DUCT_TRY_ASSIGN(
                    const auto group,
                    runtime.AllocateBindGroup(
                        {.layout = bindings, .kind = gpu_runtime::DescriptorKind::StorageBuffer}));
                DUCT_TRY(ray->BindTrace(group, work, bytes.size()));

                if (hardware) {
                    const auto hasInstances = [&] {
                        const auto live = device.CaptureResourceLeakReport();
                        return std::ranges::any_of(live.committedResources, [](const auto& entry) {
                            return entry.debugName == "ray_bake_as_instances";
                        });
                    };
                    EXPECT_FALSE(hasInstances());
                    const std::size_t builds = ray->HardwareBuildStats().uniqueBlas + 1;
                    for (std::size_t i = 0; i < builds; ++i) {
                        DUCT_TRY_ASSIGN([[maybe_unused]] const auto view,
                                        RenderAndReadViewport(
                                            *setup.context.platform, device,
                                            setup.context.primaryPresentationTarget, *scene.runtime,
                                            *scene.lifecycle, camera, {}, Views(), nullptr, {},
                                            nullptr, {}, [&](fg::Graph& graph) -> Result<void> {
                                                DUCT_TRY_ASSIGN(
                                                    const bool build,
                                                    ray->AppendHardwareBuild(graph.GetBuilder()));
                                                EXPECT_TRUE(build);
                                                EXPECT_EQ(hasInstances(), i + 1 == builds);
                                                return Result<void>::Ok();
                                            }));
                        ray->RecordBuildSubmission(
                            device.GraphicsRetirementToken(device.GetLastSubmittedGpuProgress()));
                        DUCT_TRY_ASSIGN(const bool retired, ray->PollHardwareBuild());
                        if (!retired)
                            return Result<void>::Err(
                                ErrorCode::InvalidState,
                                "Probe fixture render did not retire its acceleration build",
                                ErrorSubsystem::Rendering);
                    }
                    runtime.CollectRetired();
                    EXPECT_FALSE(hasInstances());
                    EXPECT_EQ(ray->HardwareBuildStats().instances, enclosed ? 1U : 0U);
                }
                const auto execute = [&](fg::Graph& graph) -> Result<void> {
                    auto& b = graph.GetBuilder();
                    DUCT_TRY_ASSIGN(const auto trace, ray->ImportTrace(b));
                    const auto src = b.ImportBuffer(
                        "Probe fixture work", work,
                        {.sizeBytes = bytes.size(),
                         .usage = usage,
                         .initialState = ResourceState::Common,
                         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
                    const auto dst = b.ImportBuffer(
                        "Probe fixture CPU", copy,
                        {.sizeBytes = bytes.size(),
                         .usage = BufferUsage::TransferDst,
                         .memoryUsage = MemoryUsage::GpuToCpu,
                         .initialState = ResourceState::CopyDst,
                         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
                    const auto op = [&](std::uint32_t kind, std::uint32_t samples, std::uint32_t y,
                                        std::uint32_t sampleFirst = 0) -> Result<void> {
                        const IrradianceBakeParameters params{.op = kind,
                                                              .tier = 1,
                                                              .activeSlots = 1,
                                                              .sampleFirst = sampleFirst,
                                                              .sampleCount = samples,
                                                              .gridBase = grids,
                                                              .slotBase = slots,
                                                              .hitBase = hits,
                                                              .statsBase = stats,
                                                              .geometryBase = geom,
                                                              .energyBase = energy,
                                                              .pathBase = paths,
                                                              .packedBase = packed,
                                                              .faultBase = fault,
                                                              .sampleStride = 3280};
                        DUCT_TRY(b.BeginPass(
                            "Probe fixture dispatch/" + std::to_string(kind) + "/" +
                                std::to_string(sampleFirst),
                            fg::PassType::Compute,
                            [&, params, y](fg::ExecuteContext& c) -> Result<void> {
                                DUCT_TRY(c.commandList.SetComputePipeline(pipeline));
                                DUCT_TRY(c.commandList.SetComputeBindGroup(0, layout, group));
                                DUCT_TRY(c.commandList.PushConstants(
                                    layout, ShaderStageMask::Compute, 0,
                                    std::as_bytes(std::span{&params, 1})));
                                return c.commandList.Dispatch(1, y, 1);
                            },
                            {.hasSideEffects = true}));
                        DUCT_TRY(ray->ReadTrace(b, trace));
                        return b.ReadWriteStorage(src);
                    };
                    DUCT_TRY(op(DUCT_PROBE_RELOCATE_TRACE, 64, 1));
                    DUCT_TRY(op(DUCT_PROBE_REVALIDATE, 64, 1));
                    for (std::uint32_t start = 0; start < 3280; start += 256) {
                        const auto n = std::min<std::uint32_t>(3280U - start, 256U);
                        DUCT_TRY(op(DUCT_PROBE_GEOMETRY_TRACE, n, (n + 63) / 64, start));
                    }
                    DUCT_TRY(op(DUCT_PROBE_GEOMETRY_REDUCE, 0, 232));
                    for (std::uint32_t start = 0; start < 1024; start += 128) {
                        DUCT_TRY(op(DUCT_PROBE_ENERGY_TRACE, 128, 2, start));
                        DUCT_TRY(op(DUCT_PROBE_ENERGY_REDUCE, 128, 36, start));
                    }
                    DUCT_TRY(op(DUCT_PROBE_PACK, 0, 3));
                    DUCT_TRY(b.BeginPass("Probe fixture readback", fg::PassType::Copy,
                                         [&](fg::ExecuteContext& c) {
                                             return c.commandList.CopyBufferRegion(work, 0, copy, 0,
                                                                                   bytes.size());
                                         },
                                         {.hasSideEffects = true}));
                    DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                    fg::FrameQueueIntent::Graphics));
                    return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                   fg::FrameQueueIntent::Graphics);
                };
                DUCT_TRY_ASSIGN([[maybe_unused]] const auto view,
                                RenderAndReadViewport(*setup.context.platform, device,
                                                      setup.context.primaryPresentationTarget,
                                                      *scene.runtime, *scene.lifecycle, camera, {},
                                                      Views(), nullptr, {}, nullptr, {}, execute));
                const GpuRetirementToken completed =
                    device.GraphicsRetirementToken(device.GetLastSubmittedGpuProgress());
                ray->RecordSubmission(completed);
                DUCT_TRY(device.ReadBuffer(copy, 0, bytes));
                DUCT_TRY(runtime.RetireBindGroup(group, completed));
                runtime.CollectRetired();
                DUCT_TRY(ray->Shutdown());
                device.DestroyComputePipeline(pipeline);
                device.DestroyPipelineLayout(layout);
                device.DestroyBindGroupLayout(bindings);
                device.DestroyShaderModule(shader);
                device.DestroyBuffer(work);
                device.DestroyBuffer(copy);
                return Result<void>::Ok();
            }();
            ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
            EXPECT_EQ(data[fault][0], UINT32_MAX);
            EXPECT_FLOAT_EQ(std::bit_cast<float>(data[stats][0]), 0.F);
            const auto texels = std::span{data}.subspan(packed, DUCT_PROBE_PACK_WORDS);
            std::array<std::uint16_t, 1028> half;
            std::memcpy(half.data(), texels.data(), sizeof(half));
            const auto reference = math::FloatToHalfBits(enclosed ? 0.F : radiance * math::kPi);
            const auto one = math::FloatToHalfBits(1.F);
            for (std::size_t i = 0; i < 256; ++i) {
                if (i % 4 == 3)
                    EXPECT_EQ(half[i], one);
                else
                    EXPECT_LE(std::abs(int(half[i]) - int(reference)), enclosed ? 0 : 2) << i;
            }
            for (std::size_t i = 256; i < 1024; ++i)
                EXPECT_EQ(half[i], (i - 256) / 32 < 16 || !enclosed ? one : 0U) << i;
            EXPECT_EQ((std::array{half[1024], half[1025], half[1026], half[1027]}),
                      (std::array<std::uint16_t, 4>{0, 0, 0, one}));
            // Feed the GPU tile through the existing v3 payload validator/serializer without
            // assigning semantics to spare channels or tightening the atlas to only valid slots.
            resource::IrradianceVolumeResourceDesc desc{
                .volumeId = {0x1f2b, 0x3348}, .grid = {{{0, 0, 0}, {1, 1, 1}}, {1, 1, 1}}};
            desc.maxDistance = desc.grid.MaxDistance();
            const auto atlas = resource::MakeIrradianceGeometryLayout(desc.grid);
            const auto index = desc.grid.SkyIndex(0);
            ASSERT_EQ(index, 13U);
            const auto payload = std::as_bytes(std::span{half});
            desc.irradiance.assign(payload.begin(), payload.begin() + 512);
            desc.geometry.resize(1536ULL * atlas.SlotCount());
            desc.probeData.resize(8ULL * atlas.SlotCount());
            const std::size_t rowBytes = 64ULL * atlas.columns;
            for (std::size_t row = 0; row < 24; ++row)
                std::memcpy(desc.geometry.data() + ((index / atlas.columns) * 24 + row) * rowBytes +
                                64 * (index % atlas.columns),
                            payload.data() + 512 + row * 64, 64);
            std::memcpy(desc.probeData.data() + index * 8, payload.data() + 2048, 8);
            const auto serialized = resource::WriteIrradianceVolumeToBytes(
                resource::IrradianceVolumeResource{std::move(desc)});
            ASSERT_TRUE(serialized.IsOk()) << FormatError(serialized.GetError());
        }
    }
}

TEST_F(ForwardRayLightmaps, ReflectionAndSurfaceBakeShareSerialGpuWork) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, .6F}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    bool captured = false, traced = false;
    for (int frame = 0; frame < 180 && bake->HasWork(); ++frame) {
        const auto advance = bake->Observe(editorRequest, false, projectAssets);
        ASSERT_TRUE(advance.IsOk()) << FormatError(advance.GetError());
        if (bake->Capture()) {
            EXPECT_TRUE(traced);
            EXPECT_NE(scene.scene.GetLightmaps(), nullptr);
            captured = true;
        }
        if (bake->Status().stage == editor::LightingBakeStage::Lightmaps) {
            EXPECT_FALSE(captured);
            EXPECT_EQ(bake->Capture(), nullptr);
            traced = true;
        }
        const auto draw = Draw();
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
    }
    EXPECT_TRUE(traced);
    EXPECT_TRUE(captured);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    EXPECT_EQ(bake->ProbeState(*scene.scene.GetSceneId(probe)).validity,
              editor::LightingProbeValidity::NotSaved);
    EXPECT_NEAR(SampleLightmap(1).x, .25F * math::kPi, .001F);
}

TEST_F(ForwardRayLightmaps, PhysicalSkyPublishesAndRebindsAllThreeLightingStages) {
    using namespace duct;
    // Register the fixture BRDF LUT, then remove the HDRI input from the scene contract.
    ASSERT_TRUE(Sky(.25F).IsOk());
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& value) {
        value.skyMode = scene::SkyMode::Physical;
        value.environment = {};
        value.fogEnabled = value.fogVolumetric = true;
    });
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(volume, {.scale = {3, 2, 2}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(volume, scene::IrradianceVolume{.spacing = 1.F})
            .IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, .6F}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    camera.projectionMatrix = float4x4::TryPerspective(.8F, 1.F, .05F, 10.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    const auto count = [&](std::string_view name) {
        const auto live = gpu.CaptureLeakReport();
        const auto matches = [&](const auto& record) { return record.debugName == name; };
        return std::ranges::count_if(live.poolAllocations, matches) +
               std::ranges::count_if(live.descriptorAllocations, matches);
    };
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(Draw().IsOk());
    const auto frameBindings = count("scene_frame_binding");
    const auto references = count("physical_sky_reference_draw");
    ASSERT_GT(frameBindings, 0);
    ASSERT_EQ(count("froxel"), 4);
    const auto viewportSuffix = "/" + Views().front().outputId.value;
    ASSERT_EQ(references, 1);

    bake->RebuildAll();
    std::uint64_t catalogRevision = 0;
    unsigned computeBatches = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(projectAssets.Poll().IsOk());
        if (const auto snapshot = projectAssets.Snapshot();
            snapshot && snapshot->revision != catalogRevision) {
            catalogRevision = snapshot->revision;
            if (!snapshot->reboundAssets.empty()) {
                documentResources.AcquireSceneResources(scene.scene);
                bake->NotifyAssetsChanged(snapshot->reboundAssets);
            }
        }
        const auto advanced = bake->Observe(editorRequest, false, projectAssets);
        ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
        if (auto* capture = bake->Capture()) {
            const auto offered = capture->NextViews();
            ASSERT_TRUE(offered.IsOk()) << FormatError(offered.GetError());
            for (const auto& face : offered.Unwrap())
                EXPECT_TRUE(face.request.captureReflectionRadiance);
        }
        const auto draw = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, Views(), nullptr, {}, bake.get(), {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                unsigned froxelPasses = 0;
                for (const auto& declaration : graph.GetBuilder().GetDeclarations()) {
                    if (declaration.name.starts_with("Probe bake/"))
                        ++computeBatches;
                    if (declaration.name.starts_with("volumetric_fog_")) {
                        EXPECT_TRUE(declaration.name.ends_with(viewportSuffix));
                        ++froxelPasses;
                    }
                    EXPECT_FALSE(declaration.name.starts_with("physical_sky/viewport/"));
                    EXPECT_FALSE(declaration.name.starts_with("physical_sky/capture_height/"));
                }
                EXPECT_EQ(froxelPasses, 3U);
                return Result<void>::Ok();
            });
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
        EXPECT_EQ(count("froxel"), 4);
        EXPECT_EQ(count("Viewport sky view"), 0);
        EXPECT_EQ(count("physical_sky_view_compute"), 0);
        EXPECT_EQ(count("physical_sky_view_draw"), 0);
    }
    ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
    EXPECT_EQ(bake->Status().worldClones, 1U);
    EXPECT_EQ(bake->Status().raySceneBuilds, 1U);
    EXPECT_EQ(bake->Status().maskAlphaUploads, 1U);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
    EXPECT_FALSE(scene.world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.IsNull());
    EXPECT_FALSE(scene.world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.IsNull());
    EXPECT_GT(SampleLightmap(1).z, .001F);
    EXPECT_GT(computeBatches, 0U);
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(Draw().IsOk());
    gpu.CollectRetired();
    EXPECT_EQ(count("scene_frame_binding"), frameBindings);
    EXPECT_EQ(count("physical_sky_reference_draw"), references);
}

TEST_F(ForwardRayLightmaps, IrradianceOnlyPublishesSkyAndOccludedRoomAndSurvivesCancel) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(volume, {.scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(volume, scene::IrradianceVolume{.spacing = 1.F})
            .IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    for (const bool enclosed : {false, true}) {
        if (enclosed) {
            const auto box = Box({-4, -4, -4}, {4, 4, 4});
            std::vector<StaticMeshVertex> vertices(box.GetVertices().begin(),
                                                   box.GetVertices().end());
            std::vector<std::uint32_t> indices(box.GetIndices().begin(), box.GetIndices().end());
            for (auto& vertex : vertices) {
                vertex.normal = -vertex.normal;
                vertex.texCoord1 = {};
            }
            for (std::size_t i = 0; i < indices.size(); i += 3)
                std::swap(indices[i + 1], indices[i + 2]);
            ASSERT_TRUE(AddMesh(712, MeshResource{std::move(vertices), std::move(indices)}, black,
                                {}, false)
                            .IsOk());
        }
        for (const auto backend : {editor::RayBakeBackendPreference::Software,
                                   editor::RayBakeBackendPreference::Hardware}) {
            if (backend == editor::RayBakeBackendPreference::Hardware &&
                !Device().GetFeatureProfile().supportsInlineRayQuery)
                continue;
            editorRequest.rayBakeBackend = backend;
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            bake->BakeIrradianceOnly();
            std::uint64_t epoch = 0;
            const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(4);
            while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
                ASSERT_TRUE(projectAssets.Poll().IsOk());
                if (const auto snapshot = projectAssets.Snapshot();
                    snapshot && snapshot->revision != epoch) {
                    epoch = snapshot->revision;
                    if (!snapshot->reboundAssets.empty()) {
                        documentResources.AcquireSceneResources(scene.scene);
                        bake->NotifyAssetsChanged(snapshot->reboundAssets);
                    }
                }
                const auto advanced = bake->Observe(editorRequest, false, projectAssets);
                ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
                EXPECT_EQ(bake->Capture(), nullptr);
                if (bake->HasWork()) {
                    const auto draw = Draw();
                    ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
                }
            }
            ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
            ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete)
                << bake->Status().diagnostic;
            EXPECT_EQ(bake->Status().worldClones, 1U);
            EXPECT_EQ(bake->Status().raySceneBuilds, 1U);
            EXPECT_EQ(bake->Status().maskAlphaUploads, 1U);
            EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
            const auto& ref =
                scene.world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance;
            ASSERT_FALSE(ref.IsNull());
            const auto handle =
                scene_renderer::FindLoadedResourceRef(ref, scene.assets, scene.resources);
            ASSERT_TRUE(handle.IsOk()) << FormatError(handle.GetError());
            const auto resource = scene.resources.Get(handle.Unwrap());
            ASSERT_TRUE(resource.IsOk()) << FormatError(resource.GetError());
            const auto& desc = resource.Unwrap().get().GetDesc();
            const auto target = math::FloatToHalfBits(enclosed ? 0.F : .25F * math::kPi);
            for (std::size_t i = 0; i < desc.probeData.size(); i += 8) {
                if (i / 8 >= desc.grid.SkyProbeCount())
                    break;
                std::uint16_t validity = 0;
                std::memcpy(&validity, desc.probeData.data() + i + 6, sizeof(validity));
                EXPECT_EQ(validity, math::FloatToHalfBits(1.F));
            }
            for (std::size_t i = 0; i < desc.irradiance.size(); i += 8) {
                std::array<std::uint16_t, 4> packed{};
                std::memcpy(packed.data(), desc.irradiance.data() + i, 8);
                for (std::uint32_t c = 0; c < 3; ++c)
                    EXPECT_LE(std::abs(int(packed[c]) - int(target)), enclosed ? 0 : 2);
                EXPECT_EQ(packed[3], math::FloatToHalfBits(1.F));
            }
            // Cancel a second run after its first submitted geometry dispatch. The previously
            // published DIRV stays associated while the in-flight workspace retires.
            if (!enclosed) {
                const auto previous = ref.assetId;
                bake->BakeIrradianceOnly();
                bool submittedGeometry = false;
                const auto cancelDeadline =
                    std::chrono::steady_clock::now() + std::chrono::minutes(4);
                while (!submittedGeometry && std::chrono::steady_clock::now() < cancelDeadline) {
                    const auto observed = bake->Observe(editorRequest, false, projectAssets);
                    ASSERT_TRUE(observed.IsOk()) << FormatError(observed.GetError());
                    ASSERT_TRUE(bake->HasWork()) << bake->Status().diagnostic;
                    const auto draw = RenderAndReadViewport(
                        *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                        *scene.runtime, *scene.lifecycle, camera, {}, Views(), nullptr, {},
                        bake.get(), {}, [&](frame_graph::Graph& graph) {
                            for (const auto& declaration : graph.GetBuilder().GetDeclarations())
                                submittedGeometry |= declaration.name.starts_with("Probe bake/2/");
                            return Result<void>::Ok();
                        });
                    ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
                }
                ASSERT_TRUE(submittedGeometry);
                const auto cancelStart = std::chrono::steady_clock::now();
                bake->Cancel();
                EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Cancelled);
                EXPECT_LT(std::chrono::steady_clock::now() - cancelStart,
                          std::chrono::milliseconds(250));
                while (bake->HasWork() && std::chrono::steady_clock::now() < cancelDeadline) {
                    const auto advanced = bake->Observe(editorRequest, false, projectAssets);
                    ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
                    if (bake->HasWork())
                        ASSERT_TRUE(Draw().IsOk());
                }
                ASSERT_FALSE(bake->HasWork());
                EXPECT_EQ(scene.world.TryGetComponent<scene::IrradianceVolume>(volume)
                              ->irradiance.assetId,
                          previous);
                auto& runtime = *setup.context.gpuRuntime;
                runtime.CollectRetired();
                EXPECT_EQ(runtime.CaptureLedgerSnapshot().readbackTicketCount, 0U);
            }
        }
    }
}

TEST_F(ForwardRayLightmaps, IrradianceOnlyRejectsFiniteEnergyThatDoesNotFitDirv) {
    using namespace duct;
    // Radiance is representable in the source cubemap; E = pi*L cannot be stored in DIRV v3.
    ASSERT_TRUE(Sky(65504.F).IsOk());
    const auto entity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(entity, {.scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(entity, scene::IrradianceVolume{.spacing = 1.F})
            .IsOk());
    editorRequest.mode = editor::LightingBakeMode::IrradianceOnly;
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    auto polled = Result<void>::Ok();
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        polled = bake->Poll();
        if (polled.IsErr() || !bake->HasWork())
            break;
        const auto drawn = Draw();
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
    }
    ASSERT_TRUE(polled.IsErr());
    EXPECT_EQ(polled.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Failed);
    EXPECT_FALSE(bake->IrradianceForFrame());
    EXPECT_TRUE(scene.world.TryGetComponent<scene::IrradianceVolume>(entity)->irradiance.IsNull());
}

TEST_F(ForwardRayLightmaps, RegisteredLightingReusesFreshStagesAndRebuildsOnlyOnRequest) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(volume).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    auto& light =
        scene.world.AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 3})
            .Unwrap()
            .get();
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto& world = scene.world;
    std::uint64_t catalogRevision = 0;
    const auto run = [&](bool expectGi, bool expectReflection, bool expectLightmap) {
        bool gi = false, reflection = false, lightmap = false;
        // This exercises stage reuse, including the extra full bake after changing probe spacing.
        const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(2);
        while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
            ASSERT_TRUE(projectAssets.Poll().IsOk());
            if (const auto snapshot = projectAssets.Snapshot();
                snapshot && snapshot->revision != catalogRevision) {
                catalogRevision = snapshot->revision;
                if (!snapshot->reboundAssets.empty()) {
                    documentResources.AcquireSceneResources(scene.scene);
                    bake->NotifyAssetsChanged(snapshot->reboundAssets);
                }
            }
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            const auto status = bake->Status();
            const auto stage = status.stage;
            if (stage == editor::LightingBakeStage::Reflections && bake->Capture()) {
                EXPECT_EQ(lightmap, expectLightmap);
                ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
                EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
                reflection = true;
            } else if (stage == editor::LightingBakeStage::IrradianceFinal &&
                       status.completedProbes > 0) {
                EXPECT_FALSE(lightmap);
                gi = true;
            }
            if (stage == editor::LightingBakeStage::Lightmaps) {
                EXPECT_EQ(bake->Capture(), nullptr);
                EXPECT_EQ(gi, expectGi);
                EXPECT_FALSE(reflection);
                lightmap = true;
            }
            ASSERT_TRUE(Draw().IsOk()) << bake->Status().diagnostic;
        }
        ASSERT_FALSE(bake->HasWork()) << bake->StatusText() << ": " << bake->Status().diagnostic;
        EXPECT_EQ(gi, expectGi);
        EXPECT_EQ(reflection, expectReflection);
        EXPECT_EQ(lightmap, expectLightmap);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    };
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(true, true, true));
    const auto irradiance =
        world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId;
    const auto reflection =
        world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId;
    const auto* atlas = scene.scene.GetLightmaps();
    bake->NotifyAssetsChanged(
        std::array{irradiance, reflection, scene.scene.GetBakedLightmapAssetId()});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(bake->TakeFeedback(), "Lighting baked");
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);

    world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& environment) {
        environment.fogEnabled = environment.fogVolumetric = true;
        environment.fogVolumetricDistance = 100.F;
        environment.fogVolumetricAnisotropy = -.25F;
        environment.fogVolumetricExtinctionScale = 2.F;
    });
    light.volumetricScattering = 0.F;
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);
    EXPECT_EQ(world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId,
              irradiance);
    EXPECT_EQ(world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId, reflection);

    light.baked = true;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Lightmaps, Reflections out of date");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(run(false, false, true));
    bake->NotifyAssetsChanged(std::array{scene.scene.GetBakedLightmapAssetId()});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    EXPECT_EQ(bake->TakeFeedback(), "Lightmaps baked");
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(false, true, false));
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId,
              irradiance);

    auto& bounds = *world.TryGetComponent<scene::IrradianceVolume>(volume);
    bounds.spacing *= .5F;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(*scene.scene.GetSceneId(volume)).validity,
              editor::LightingProbeValidity::OutOfDate);
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(run(false, false, true));
    EXPECT_EQ(bake->StatusText(), "GI, Reflections out of date");
    EXPECT_EQ(bake->TakeFeedback(), "Lightmaps baked");
    EXPECT_EQ(bounds.irradiance.assetId, irradiance);
    EXPECT_EQ(world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId, reflection);
    const auto oldTargets = projectAssets.ReadLightingBakeTargets(
        *editorRequest.document->Source().sourceAssetId, std::array{reflection});
    ASSERT_TRUE(oldTargets.IsOk()) << FormatError(oldTargets.GetError());
    const auto prior = std::ranges::find(oldTargets.Unwrap(), reflection,
                                         &asset_database::LightingBakeTarget::assetId);
    ASSERT_NE(prior, oldTargets.Unwrap().end());
    ASSERT_EQ(prior->kind, resource::asset_kind_ids::kReflectionProbe);
    EXPECT_TRUE(bake->Publish(projectAssets, std::span{&*prior, 1}).IsErr());

    // Refreshing only the stale probes must not rebake the freshly attached surface atlas.
    const auto* currentAtlas = scene.scene.GetLightmaps();
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(true, true, false));
    EXPECT_EQ(scene.scene.GetLightmaps(), currentAtlas);
    bake->RebuildAll();
    ASSERT_NO_FATAL_FAILURE(run(true, true, true));
}

class ForwardIrradiancePreview : public ForwardIrradianceIsolation {
  protected:
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        for (auto entity : probeEntities)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>(
            [&](auto entity, auto& volume) {
                volume.spacing = 8;
                volumeId = *scene.scene.GetSceneId(entity);
                volumeEntity = entity;
            });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment = {.assetId = environments[0]};
        editorRequest.mode = duct::editor::LightingBakeMode::Preview;
    }
    auto Description() -> duct::resource::IrradianceVolumeResourceDesc {
        const auto preview = bake->IrradianceForFrame();
        const auto handle =
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(*preview);
        return scene.resources.Get(handle).Unwrap().get().GetDesc();
    }
    void FinishFinal() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (bake->Status().phase != duct::editor::LightingBakePhase::Complete &&
               std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
            EXPECT_EQ(bake->Capture(), nullptr) << "Irradiance does not create capture views";
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        }
        EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    }
    duct::core::SceneEntityId volumeId;
    duct::ecs::EntityHandle volumeEntity;
};

TEST_F(ForwardIrradiancePreview, SameInputResumesOnceAndCancelFinalRetainsPreview) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    const auto preview = bake->IrradianceForFrame();
    const auto metadata = Description().probeData;
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradianceFinal);
    ASSERT_EQ(bake->Capture(), nullptr);
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    EXPECT_EQ(bake->IrradianceForFrame(), preview);
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal());
    EXPECT_EQ(Description().probeData, metadata); // Offsets and validity are reused byte-for-byte.
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::NotSaved);
    const auto undo = commands.GetUndoCursor();
    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_FALSE(bake->IrradianceForFrame());
    EXPECT_EQ(commands.GetUndoCursor(), undo);
    EXPECT_EQ(bake->TakeFeedback(), "Baked lighting cleared");
    ASSERT_NO_FATAL_FAILURE(Request());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    bake->Cancel();
}

TEST_F(ForwardIrradiancePreview, BakeDuringPreviewReflectionsDoesNotReplaceTheActiveRequest) {
    const auto reflection = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::ReflectionProbe>(reflection).IsOk());
    probeEntities.push_back(reflection);
    editorRequest.quality = {.cubeSize = 4, .sampleStages = {1}};
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] {
        return bake->Status().stage == duct::editor::LightingBakeStage::Reflections &&
               bake->Capture();
    }));
    const auto preview = bake->IrradianceForFrame();
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    bake->Bake();
    std::uint32_t reflectionFaces = 0;
    for (int frame = 0;
         frame < 80 && bake->Status().phase != duct::editor::LightingBakePhase::Complete; ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (auto* capture = bake->Capture()) {
            auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                EXPECT_TRUE(view.request.captureReflectionRadiance);
                EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
                ASSERT_TRUE(view.request.irradianceVolume);
                EXPECT_EQ(bake->IrradianceForFrame(), preview);
                ++reflectionFaces;
            }
        }
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(reflectionFaces, 6U);
    EXPECT_EQ(bake->ProbeState(*scene.scene.GetSceneId(reflection)).validity,
              duct::editor::LightingProbeValidity::Preview);
}

TEST_F(ForwardIrradiancePreview, AutoPreviewWithLinkedGiSettlesWithoutFinalOrPublication) {
    using namespace duct;
    const AssetId linked{0x91b8, 1};
    const auto grid = resource::MakeIrradianceGrid({{-3, 0, -3}, {3, 3, 3}}, 8).Unwrap();
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/preview/linked.gi",
                            resource::IrradianceVolumeResource{
                                tests::MakeUniformIrradianceVolume(volumeId, grid, {1, 1, 1})})
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(linked, "/preview/linked.gi",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId = linked;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(true);
    const auto before = *scene.world.TryGetComponent<scene::Transform>(volumeEntity);
    auto after = before;
    after.position.x += .125F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(volumeId,
                                                                                     before, after),
                             document->CommandContext())
                    .IsOk());
    const auto undo = commands.GetUndoCursor();
    int settled = 0;
    for (int frame = 0; frame < 100 && settled < 3; ++frame) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        EXPECT_NE(bake->Status().stage, editor::LightingBakeStage::IrradianceFinal);
        EXPECT_FALSE(bake->Status().saving);
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        settled = bake->Status().phase == editor::LightingBakePhase::Complete ? settled + 1 : 0;
    }
    ASSERT_EQ(settled, 3) << bake->Status().diagnostic;
    EXPECT_FALSE(
        bake->BakeStartedNs()); // Completed memory previews must stop recording idle frames.
    EXPECT_FALSE(bake->HasWork());
    EXPECT_FALSE(bake->Status().published);
    EXPECT_FALSE(projectAssets.IsScanning());
    EXPECT_EQ(commands.GetUndoCursor(), undo);
    EXPECT_EQ(
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId,
        linked);
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Preview);
    // Removing only a derived association retains the current memory Preview. Clear must
    // then rebase its result identity, rather than treating its removal as another auto edit.
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance = {};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Clear().IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_FALSE(bake->IrradianceForFrame());
}

TEST_F(ForwardIrradiancePreview, ChangedInputAndCancelledPreviewRequireFreshPlacement) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    // This known author transform is a physical input, not a UI-only change.
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(volumeEntity);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 volumeId, before, after),
                             document->CommandContext())
                    .IsOk());
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    EXPECT_EQ(bake->Status().completedProbes, 0U);
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    EXPECT_EQ(bake->Status().completedProbes, 0U);
    bake->Cancel();
}

TEST_F(ForwardIrradiancePreview, ReflectionEditReusesPreviewGiAndUpdatesCapturePosition) {
    using namespace duct;
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    probeEntities.push_back(probe);
    const auto id = *scene.scene.GetSceneId(probe);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto irradiance = Description().irradiance;
    const auto before = *scene.world.TryGetComponent<scene::Transform>(probe);
    auto after = before;
    after.position.x = .125F;
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<editor_documents::SetTransformCommand>(id, before, after),
                     document->CommandContext())
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Preview);
    bake->Preview();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    EXPECT_TRUE(bake->StatusText().starts_with("Reflections "));
    std::uint32_t faces = 0;
    for (int frame = 0; frame < 80 && bake->Status().phase != editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        if (auto* capture = bake->Capture()) {
            ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
            const auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                EXPECT_TRUE(view.request.captureReflectionRadiance);
                ASSERT_TRUE(view.request.irradianceVolume);
                const auto captureCamera =
                    std::get<render_runtime::ViewExternalCamera>(view.request.camera);
                EXPECT_FLOAT_EQ(captureCamera.view.cameraPosition.x, after.position.x);
                ++faces;
            }
        }
        const auto frameResult = Draw();
        ASSERT_TRUE(frameResult.IsOk()) << FormatError(frameResult.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    EXPECT_EQ(faces, 6U);
    EXPECT_EQ(Description().irradiance, irradiance);
    EXPECT_EQ(bake->ProbeState(id).validity, editor::LightingProbeValidity::Preview);
}

TEST_F(ForwardIrradiancePreview, PublishedGiIsReusedAndFullyFreshBakeDoesNotStartWork) {
    using namespace duct;
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    probeEntities.push_back(probe);
    const auto id = *scene.scene.GetSceneId(probe);
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto irradiance = Description().irradiance;
    const auto linked =
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance;
    ASSERT_FALSE(linked.IsNull());
    const auto before = *scene.world.TryGetComponent<scene::Transform>(probe);
    auto after = before;
    after.position.x = .125F;
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<editor_documents::SetTransformCommand>(id, before, after),
                     document->CommandContext())
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Baked);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    for (int frame = 0; frame < 80 && bake->Status().phase != editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
        const auto frameResult = Draw();
        ASSERT_TRUE(frameResult.IsOk()) << FormatError(frameResult.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    EXPECT_EQ(Description().irradiance, irradiance);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId,
        linked.assetId);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
}

TEST_F(ForwardIrradiancePreview, OpenCavityCoreIsInvalidAfterRecapture) {
    // Five cube faces cover 5/6 of the sphere at the center. The missing face makes
    // containment false, and the .15 m exit exceeds the grid's .05625 m offset bound.
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    AddSlab(vertices, indices, {-.15F, 1.35F, -.15F}, {.15F, 1.65F, .15F});
    indices.resize(5 * 6);
    const AssetId cavity{0x9162, 3};
    RegisterRayMesh(cavity, MeshResource{std::move(vertices), std::move(indices),
                                         std::vector<MeshResource::SubMesh>{{0, 5 * 6, 0}}});
    AddRenderable(scene.scene, scene.world, cavity, {0x9161, 1}, 0);
    ASSERT_TRUE(
        scene.scene
            .SetTransform(volumeEntity, {.position = {0, 1.5F, 0}, .scale = {.125F, .125F, .125F}})
            .IsOk());
    scene.world.TryGetComponent<duct::scene::IrradianceVolume>(volumeEntity)->spacing = .25F;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto preview = Description();
    const auto validity = preview.grid.SkyIndex(0) * 8 + 6;
    EXPECT_EQ(preview.probeData[validity], std::byte{0});
    EXPECT_EQ(preview.probeData[validity + 1], std::byte{0});
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal());
    EXPECT_EQ(Description().probeData, preview.probeData);
}

TEST_F(ForwardRayLightmaps, IrradiancePublishesWholeTiersAndKeepsFinalOnCancel) {
    using namespace duct;
    ASSERT_TRUE(AddMesh(716, Quad(.2F), white, {0, 0, -.1F}, false).IsOk());
    const auto entity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    using Stage = editor::LightingBakeStage;
    editor::IrradiancePreview accepted, preview;
    std::vector<Stage> published;
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (!bake->HasWork())
            break;
        const auto stage = bake->Status().stage;
        const auto offered = bake->IrradianceForFrame();
        if (bake->Status().phase == editor::LightingBakePhase::Uploading)
            EXPECT_NE(offered, accepted);
        else
            EXPECT_EQ(offered, accepted);
        EXPECT_EQ(bake->Capture(), nullptr);
        const auto drawn = Draw();
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        auto current = bake->IrradianceForFrame();
        if (current != accepted) {
            accepted = std::move(current);
            published.push_back(stage);
            if (stage == Stage::IrradiancePreview)
                preview = accepted;
        }
    }
    EXPECT_EQ(published, (std::vector{Stage::IrradiancePreview, Stage::IrradianceFinal}));
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    ASSERT_TRUE(preview);
    ASSERT_TRUE(accepted);
    EXPECT_NE(accepted, preview);
    const auto desc = [&](const editor::IrradiancePreview& snapshot) {
        return scene.resources.Get(
            std::get<resource::Handle<resource::IrradianceVolumeResource>>(*snapshot));
    };
    const auto finalData = desc(accepted), previewData = desc(preview);
    ASSERT_TRUE(finalData.IsOk());
    ASSERT_TRUE(previewData.IsOk());
    EXPECT_TRUE(resource::ValidateIrradianceVolume(finalData.Unwrap().get().GetDesc()).IsOk());
    EXPECT_EQ(finalData.Unwrap().get().GetDesc().probeData,
              previewData.Unwrap().get().GetDesc().probeData);
    auto forced = editorRequest;
    forced.mode = editor::LightingBakeMode::IrradianceOnly;
    ASSERT_TRUE(bake->Request(forced).IsOk());
    bake->Cancel();
    EXPECT_EQ(bake->IrradianceForFrame(), accepted);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end)
        ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_FALSE(bake->HasWork());
}

TEST_F(ForwardRayLightmaps, FinalGiPrecedesReflectionAndBothPublishAssociateClearAndUndoTogether) {
    using namespace duct;
    ASSERT_TRUE(AddMesh(716, Quad(.2F), white, {}, false).IsOk());
    for (float x : {-.25F, .25F}) {
        const auto probe = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {x, 0, 1}}).IsOk());
        ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
        probeEntities.push_back(probe);
    }

    const std::array volumeEntities{scene.scene.CreateEntity().Unwrap(),
                                    scene.scene.CreateEntity().Unwrap()};
    const std::array volumeIds{*scene.scene.GetSceneId(volumeEntities[0]),
                               *scene.scene.GetSceneId(volumeEntities[1])};
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(volumeEntities[0]).IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::IrradianceVolume>(volumeEntities[1],
                                                           scene::IrradianceVolume{.spacing = .5F})
                    .IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bool reflectionUsedFinalGi = false;
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (bake->Status().stage == duct::editor::LightingBakeStage::Reflections &&
            bake->Capture()) {
            const auto views = bake->Capture()->NextViews();
            ASSERT_TRUE(views.IsOk());
            if (!views.Unwrap().empty()) {
                const auto& view = views.Unwrap().front().request;
                EXPECT_TRUE(view.captureReflectionRadiance);
                ASSERT_TRUE(view.irradianceVolume);
                const auto& expected =
                    *std::get<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(
                        *bake->IrradianceForFrame());
                const auto& actual =
                    *std::get<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(
                        *view.irradianceVolume);
                ASSERT_EQ(expected.regions.size(), 2);
                ASSERT_EQ(actual.regions.size(), expected.regions.size());
                for (std::size_t i = 0; i < expected.regions.size(); ++i) {
                    EXPECT_EQ(actual.regions[i].volumeId, expected.regions[i].volumeId);
                    EXPECT_EQ(actual.regions[i].source, expected.regions[i].source);
                }
                reflectionUsedFinalGi = true;
            }
        }
        auto drawn = Draw();
        ASSERT_TRUE(drawn.IsOk()) << duct::FormatError(drawn.GetError());
    }
    ASSERT_TRUE(reflectionUsedFinalGi);
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    std::array<core::AssetId, 2> giAssets;
    std::array<std::vector<std::byte>, 2> expected;
    for (std::size_t i = 0; i < volumeEntities.size(); ++i) {
        const auto* volume =
            scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[i]);
        ASSERT_FALSE(volume->irradiance.IsNull());
        giAssets[i] = volume->irradiance.assetId;
        EXPECT_TRUE(scene.resources.IsValid(volume->irradiance.GetCachedHandle()));
        expected[i] = scene.resources.Get(volume->irradiance.GetCachedHandle())
                          .Unwrap()
                          .get()
                          .GetDesc()
                          .irradiance;
    }
    EXPECT_NE(giAssets[0], giAssets[1]);
    EXPECT_TRUE(bake->Status().published);
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities)
        EXPECT_FALSE(
            scene.world.TryGetComponent<scene::ReflectionProbe>(entity)->reflection.IsNull());
    const auto sourceSequence = commands.SourceEditSequence();
    ASSERT_TRUE(document->Save().IsOk());
    duct::ecs::World reopenedWorld;
    duct::scene::World reopened(reopenedWorld);
    const auto saved = duct::editor::ReadBinaryFile(source.absolutePath);
    ASSERT_TRUE(saved.IsOk());
    ASSERT_TRUE(serializer.Load(reopened, saved.Unwrap()).IsOk());
    for (std::size_t i = 0; i < volumeIds.size(); ++i) {
        const auto reopenedVolume = reopened.FindBySceneId(volumeIds[i]);
        ASSERT_TRUE(reopenedVolume);
        EXPECT_EQ(reopenedWorld.TryGetComponent<scene::IrradianceVolume>(*reopenedVolume)
                      ->irradiance.assetId,
                  giAssets[i]);
    }
    ASSERT_TRUE(bake->Clear().IsOk());
    for (auto entity : volumeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<scene::IrradianceVolume>(entity)->irradiance.IsNull());
    EXPECT_FALSE(bake->IrradianceForFrame());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<scene::ReflectionProbe>(entity)->reflection.IsNull());
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    for (std::size_t i = 0; i < volumeEntities.size(); ++i) {
        const auto* volume =
            scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[i]);
        EXPECT_EQ(volume->irradiance.assetId, giAssets[i]);
        ASSERT_TRUE(scene.resources.IsValid(volume->irradiance.GetCachedHandle()));
        EXPECT_EQ(scene.resources.Get(volume->irradiance.GetCachedHandle())
                      .Unwrap()
                      .get()
                      .GetDesc()
                      .irradiance,
                  expected[i]);
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[1])->spacingScale.y = .5F;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (auto id : volumeIds)
        EXPECT_EQ(bake->VolumeState(id).validity, editor::LightingProbeValidity::OutOfDate);
    EXPECT_FALSE(bake->HasWork());
}

} // namespace duct::tests::rendering::forward_fixture
