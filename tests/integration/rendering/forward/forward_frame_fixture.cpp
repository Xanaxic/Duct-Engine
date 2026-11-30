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

#include "forward_frame_fixture.h"

namespace duct::tests::rendering::forward_fixture {

// scene_depth_normal_read reserves word 1 for the optional packed normal.
constexpr std::array kHdrRgbWords{0U, 2U, 3U};

auto AcesByte(float value) -> float {
    return 255 *
           std::clamp((value * (2.51F * value + 0.03F)) / (value * (2.43F * value + 0.59F) + 0.14F),
                      0.0F, 1.0F);
}

auto FindTonemapHdrInput(const duct::frame_graph::Builder& builder,
                         const duct::render::OutputId& output, duct::render::Extent2D extent,
                         std::string_view name) -> duct::Result<duct::frame_graph::ResourceHandle> {
    namespace fg = duct::frame_graph;
    const auto& passes = builder.GetDeclarations();
    const auto tonemap =
        std::ranges::find(passes, "tonemap/" + output.value, &fg::Builder::PassDeclaration::name);
    if (tonemap != passes.end()) {
        for (const auto& use : tonemap->uses) {
            const auto* resource = builder.FindResourceDeclarationFor(use.resource);
            if (use.state == duct::rhi::ResourceState::ShaderRead && resource &&
                resource->desc.format == duct::rhi::Format::R16G16B16A16_SFloat &&
                resource->desc.width == extent.width && resource->desc.height == extent.height &&
                (name.empty() || resource->name == name))
                return Result<fg::ResourceHandle>::Ok(use.resource);
        }
    }
    return Result<fg::ResourceHandle>::Err(ErrorCode::InvalidState,
                                           "Missing RGBA16F Tonemap input for " + output.value,
                                           ErrorSubsystem::Rendering);
}

auto TonemapHdrReadback::Image::At(int x, int y, unsigned component) const -> float {
    x = std::clamp(x, 0, int(extent.width) - 1);
    y = std::clamp(y, 0, int(extent.height) - 1);
    return std::bit_cast<float>(pixels[y * extent.width + x][kHdrRgbWords[component]]);
}

TonemapHdrReadback::~TonemapHdrReadback() {
    for (const auto& image : images_) {
        if (image.bindings.IsValid())
            device_.FreeBindGroup(image.bindings);
        if (image.staging.IsValid())
            device_.DestroyBuffer(image.staging);
    }
    if (pipeline_.IsValid())
        device_.DestroyComputePipeline(pipeline_);
    if (layout_.IsValid())
        device_.DestroyPipelineLayout(layout_);
    if (bindingLayout_.IsValid())
        device_.DestroyBindGroupLayout(bindingLayout_);
    if (shader_.IsValid())
        device_.DestroyShaderModule(shader_);
    if (sampler_.IsValid())
        device_.DestroySampler(sampler_);
}

auto TonemapHdrReadback::Initialize(const duct::shader::Library& library) -> duct::Result<void> {
    using namespace duct;
    DUCT_TRY_ASSIGN(auto kernel,
                    library.FindVariantStage({.shader = {"test.scene_depth_normal_read"},
                                              .variant = "default",
                                              .entryPoint = {"main"}},
                                             shader::Stage::Compute, device_.GetBackend()));
    DUCT_TRY_ASSIGN(shader_, device_.CreateShaderModule({.format = kernel.bytecode.format,
                                                         .stage = rhi::ShaderStage::Compute,
                                                         .bytecode = kernel.bytecode.bytes}));
    const auto reflected = shader::BuildPipelineLayoutDescriptor(kernel.reflection);
    std::vector<rhi::BindGroupLayoutEntry> entries;
    for (const auto& resource : reflected.groups.front().resources)
        entries.push_back(
            {.binding = resource.slot, .type = resource.type, .stages = resource.stages});
    DUCT_TRY_ASSIGN(bindingLayout_, device_.CreateBindGroupLayout({.bindings = entries}));
    const auto& push = kernel.reflection.pushConstants.front();
    const rhi::PushConstantRange range{
        .stages = push.stages, .offset = push.offset, .size = push.size};
    DUCT_TRY_ASSIGN(layout_,
                    device_.CreatePipelineLayout({.bindGroupLayouts = std::span{&bindingLayout_, 1},
                                                  .pushConstantRanges = std::span{&range, 1}}));
    DUCT_TRY_ASSIGN(pipeline_, device_.CreateComputePipeline(
                                   {.computeShader = shader_, .pipelineLayout = layout_}));
    DUCT_TRY_ASSIGN(sampler_, device_.CreateSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                                     .addressV = rhi::AddressMode::ClampToEdge}));
    return Result<void>::Ok();
}

auto TonemapHdrReadback::Append(duct::frame_graph::Builder& builder,
                                const duct::shader::Library& library,
                                duct::frame_graph::ResourceHandle source,
                                duct::render::Extent2D extent, const char* label)
    -> duct::Result<void> {
    if (!pipeline_.IsValid())
        DUCT_TRY(Initialize(library));
    auto& image = images_.emplace_back(Image{.extent = extent, .label = label});
    using namespace duct;
    namespace fg = frame_graph;
    const auto [width, height] = image.extent;
    const auto bytes = std::uint64_t{width} * height * sizeof(Pixel);
    DUCT_TRY_ASSIGN(image.bindings, device_.AllocateBindGroup(bindingLayout_));
    DUCT_TRY_ASSIGN(image.staging,
                    device_.CreateBuffer({.size = bytes,
                                          .usage = rhi::BufferUsage::TransferDst,
                                          .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
    DUCT_TRY_ASSIGN(
        const auto unpacked,
        builder.CreateBuffer({.sizeBytes = bytes,
                              .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferSrc,
                              .memoryUsage = rhi::MemoryUsage::GpuOnly,
                              .debugName = label}));
    const auto readback =
        builder.ImportBuffer(label, image.staging,
                             {.sizeBytes = bytes,
                              .usage = rhi::BufferUsage::TransferDst,
                              .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                              .initialState = rhi::ResourceState::CopyDst,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    DUCT_TRY(builder.BeginPass(
        std::string("Read ") + label, fg::PassType::Compute,
        [this, source, unpacked, bytes, width, height,
         group = image.bindings](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto texture, ctx.ResolveTexture(source, fg::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(auto buffer, ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Write));
            const auto sample =
                rhi::CombinedImageSamplerBinding{.texture = texture, .sampler = sampler_};
            const std::array writes{
                rhi::BindGroupWrite{.bindGroup = group,
                                    .binding = 0,
                                    .type = rhi::BindingType::CombinedImageSampler,
                                    .image = sample},
                rhi::BindGroupWrite{.bindGroup = group,
                                    .binding = 1,
                                    .type = rhi::BindingType::CombinedImageSampler,
                                    .image = sample},
                rhi::BindGroupWrite{
                    .bindGroup = group,
                    .binding = 2,
                    .type = rhi::BindingType::StorageBuffer,
                    .buffer = {.buffer = buffer, .range = bytes, .stride = sizeof(Pixel)}}};
            DUCT_TRY(device_.UpdateBindGroup(writes));
            DUCT_TRY(ctx.commandList.SetComputePipeline(pipeline_));
            DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, layout_, group));
            const std::array push{width, height, 0U, 0U};
            DUCT_TRY(ctx.commandList.PushConstants(layout_, rhi::ShaderStageMask::Compute, 0,
                                                   std::as_bytes(std::span{push})));
            return ctx.commandList.Dispatch((width + 7U) / 8U, (height + 7U) / 8U, 1);
        }));
    DUCT_TRY(builder.Read(source, rhi::ResourceState::ShaderRead,
                          fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics));
    DUCT_TRY(builder.Write(unpacked, rhi::ResourceState::ShaderWrite,
                           fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics));
    DUCT_TRY(builder.BeginPass(
        std::string("Copy ") + label, fg::PassType::Copy,
        [unpacked, readback, bytes](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto from, ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(auto to, ctx.ResolveBuffer(readback, fg::FrameAccessIntent::Write));
            return ctx.commandList.CopyBufferRegion(from, 0, to, 0, bytes);
        },
        {.hasSideEffects = true}));
    DUCT_TRY(builder.Read(unpacked, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                          fg::FrameQueueIntent::Graphics));
    return builder.Write(readback, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                         fg::FrameQueueIntent::Graphics);
}

auto TonemapHdrReadback::Read() -> duct::Result<void> {
    for (auto& image : images_) {
        image.pixels.resize(image.extent.width * image.extent.height);
        DUCT_TRY(
            device_.ReadBuffer(image.staging, 0, std::as_writable_bytes(std::span{image.pixels})));
        const auto finite = [](const Pixel& pixel) {
            return std::ranges::all_of(kHdrRgbWords, [&pixel](unsigned word) {
                return std::isfinite(std::bit_cast<float>(pixel[word]));
            });
        };
        const auto bad = std::ranges::find_if_not(image.pixels, finite);
        if (bad != image.pixels.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           std::string(image.label) +
                                               " has non-finite HDR data at texel " +
                                               std::to_string(bad - image.pixels.begin()),
                                           duct::ErrorSubsystem::Rendering);
        }
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeViewportOutputSet() -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"forward_transparency.viewport"},
        .kind = duct::render::OutputKind::ViewportTexture,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .extent = duct::render::Extent2D{.width = kCaptureWidth, .height = kCaptureHeight},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

[[nodiscard]] auto BeginRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                                     duct::render::OutputSetDesc outputSet)
    -> duct::Result<ForwardTransparencyRuntimeFrame> {
    auto tokenResult = lifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kRenderOwner,
        .outputSet = outputSet,
    });
    if (tokenResult.IsErr()) {
        return duct::PropagateError(std::move(tokenResult).TakeError(),
                                    "RenderFrameLifecycle::BeginFrame");
    }
    auto token = std::move(tokenResult).Unwrap();
    auto serialResult = token.GetFrameSerial();
    if (serialResult.IsErr()) {
        return duct::PropagateError(std::move(serialResult).TakeError(),
                                    "FrameToken::GetFrameSerial");
    }
    auto snapshotResult = duct::render::CreateFrameSnapshot(
        duct::render::FrameKind::Scene, serialResult.Unwrap(), outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return duct::PropagateError(std::move(snapshotResult).TakeError(),
                                    "CreateRenderFrameSnapshot");
    }

    return duct::Result<ForwardTransparencyRuntimeFrame>::Ok(ForwardTransparencyRuntimeFrame{
        .lifecycle = &lifecycle,
        .token = std::move(token),
        .serial = serialResult.Unwrap(),
        .snapshot = std::move(snapshotResult).Unwrap(),
        .frameContext = {},
    });
}

// Advances one product frame through the runtime without extraction: the pipeline ticks its
// residency clock, but no record is requested or touched, so last-use ages while nothing new is
// uploaded. The lifecycle frame is released with the unsubmitted-frame contract because no GPU
// work is produced.
[[nodiscard]] auto RunEmptyRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                                        duct::render_runtime::Instance& runtime)
    -> duct::Result<void> {
    auto frameResult = BeginRuntimeFrame(lifecycle);
    if (frameResult.IsErr()) {
        return duct::Result<void>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();

    auto runtimeBegin = runtime.BeginFrame(frame.snapshot, frame.token);
    if (runtimeBegin.IsErr()) {
        (void)frame.lifecycle->Abort(frame.token, duct::render::FrameAbortReason::ValidationFailed);
        (void)frame.lifecycle->RetireFrame(frame.serial);
        (void)frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
        return duct::Result<void>::Err(std::move(runtimeBegin).TakeError());
    }
    auto runtimeEnd = runtime.EndFrame(frame.serial, false);
    auto abort =
        frame.lifecycle->Abort(frame.token, duct::render::FrameAbortReason::ValidationFailed);
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    auto cancel = frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
    if (runtimeEnd.IsErr()) {
        return duct::Result<void>::Err(std::move(runtimeEnd).TakeError());
    }
    if (abort.IsErr()) {
        return duct::Result<void>::Err(std::move(abort).TakeError());
    }
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    return cancel;
}

[[nodiscard]] auto MakeQuadMesh(float left, float right, float bottom, float top, float3 normal)
    -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        {{left, bottom, 0.0f}, normal, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, bottom, 0.0f}, normal, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, top, 0.0f}, normal, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{left, top, 0.0f}, normal, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};
    std::vector<MeshResource::SubMesh> subMeshes = {{0, 6, 0}};
    return MeshResource(std::move(vertices), std::move(indices), std::move(subMeshes));
}

void RegisterMesh(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                  AssetId assetId, const char* path, MeshResource mesh) {
    auto resourceResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    ASSERT_TRUE(resourceResult.IsOk()) << resourceResult.GetError().Message();
    auto assetResult =
        assets.RegisterAsset(assetId, path, duct::resource::Traits<MeshResource>::GetTypeHash());
    ASSERT_TRUE(assetResult.IsOk()) << assetResult.GetError().Message();
}

void RegisterMaterial(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                      AssetId assetId, const char* path, float4 baseColor,
                      MaterialAlphaMode alphaMode, bool doubleSided) {
    MaterialResource material(baseColor, 0.0f, 1.0f, 1.0f, float3{0.0f, 0.0f, 0.0f},
                              duct::resource::MaterialTextureSlots{}, alphaMode, 0.5f, doubleSided);
    auto resourceResult = resources.RegisterLoaded<MaterialResource>(path, std::move(material));
    ASSERT_TRUE(resourceResult.IsOk()) << resourceResult.GetError().Message();
    auto assetResult = assets.RegisterAsset(
        assetId, path, duct::resource::Traits<MaterialResource>::GetTypeHash());
    ASSERT_TRUE(assetResult.IsOk()) << assetResult.GetError().Message();
}

void AddRenderable(duct::scene::World& sceneWorld, duct::ecs::World& world, AssetId meshAssetId,
                   AssetId materialAssetId, float z, duct::render::ObjectMaskRequest* selection) {
    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk()) << entityResult.GetError().Message();
    const auto entity = entityResult.Unwrap();

    duct::scene::Transform transform;
    transform.position = float3{0.0f, 0.0f, z};
    auto transformResult = sceneWorld.SetTransform(entity, transform);
    ASSERT_TRUE(transformResult.IsOk()) << transformResult.GetError().Message();

    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;
    meshRenderer.visible = true;
    if (selection != nullptr) {
        ASSERT_TRUE(sceneWorld.GetSceneId(entity).has_value());
        selection->selectedSceneEntityIds.push_back(*sceneWorld.GetSceneId(entity));
    }
}

void AddAmbientOnlyLight(duct::scene::World& sceneWorld, duct::ecs::World& world) {
    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk()) << entityResult.GetError().Message();
    auto& light =
        world.AddComponent<duct::scene::DirectionalLight>(entityResult.Unwrap()).Unwrap().get();
    duct::scene::Transform lightPose;
    lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(entityResult.Unwrap(), lightPose).IsOk());
    light.color = float3{1.0f, 1.0f, 1.0f};
    light.intensity = 0.0f;
    light.ambientStrength = 1.0f;
}

[[nodiscard]] auto MakeExternalCameraView() -> duct::Result<duct::scene::CameraView> {
    auto view = float4x4::TryLookAt(float3{0.0f, 0.0f, 5.0f}, float3{0.0f, 0.0f, 0.0f},
                                    float3{0.0f, 1.0f, 0.0f});
    if (view.IsErr()) {
        return duct::Result<duct::scene::CameraView>::Err(std::move(view).TakeError());
    }

    duct::scene::CameraView camera;
    camera.hasActiveCamera = true;
    camera.viewMatrix = view.Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 20.0f);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    camera.cameraPosition = float3{0.0f, 0.0f, 5.0f};
    return duct::Result<duct::scene::CameraView>::Ok(camera);
}

auto FindPass(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::PassRecord* {
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            return &pass;
        }
    }
    return nullptr;
}

auto FindResource(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::ResourceRecord* {
    for (const auto& resource : plan.resources) {
        if (resource.name == name) {
            return &resource;
        }
    }
    return nullptr;
}

[[nodiscard]] auto ValidateTransparencyCompilePlan(const duct::frame_graph::CompilePlan& plan)
    -> duct::Result<void> {
    const auto* sceneColor = FindPass(plan, "scene_color/forward_transparency.viewport");
    if (sceneColor == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_color pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* transparent = FindPass(plan, "scene_transparent/forward_transparency.viewport");
    if (transparent == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_transparent pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* tonemap = FindPass(plan, "tonemap/forward_transparency.viewport");
    if (tonemap == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing tonemap pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* sceneColorResource = FindResource(plan, "SceneColor");
    const auto* sceneDepthResource = FindResource(plan, "SceneDepth");
    if (sceneColorResource == nullptr || sceneDepthResource == nullptr ||
        sceneColorResource->lifetime != duct::frame_graph::FrameResourceLifetime::Transient ||
        sceneDepthResource->lifetime != duct::frame_graph::FrameResourceLifetime::Transient ||
        sceneColorResource->texture.IsValid() || sceneDepthResource->texture.IsValid()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Forward transparency plan must declare SceneColor and SceneDepth as transients",
            duct::ErrorSubsystem::Rendering);
    }
    if (plan.aliasPlan.allocations.empty()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData, "Forward transparency plan produced no transient allocations",
            duct::ErrorSubsystem::Rendering);
    }

    const auto sceneColorDepth = duct::frame_graph::GetDepthAttachments(*sceneColor);
    if (sceneColorDepth.empty() ||
        sceneColorDepth[0].kind != duct::frame_graph::UseKind::DepthAttachment ||
        sceneColorDepth[0].state != duct::rhi::ResourceState::DepthWrite) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "scene_color must own the depth-writing opaque/alpha-test attachment",
            duct::ErrorSubsystem::Rendering);
    }

    const auto transparentDepth = duct::frame_graph::GetDepthAttachments(*transparent);
    if (transparentDepth.empty() ||
        transparentDepth[0].kind != duct::frame_graph::UseKind::DepthReadAttachment ||
        transparentDepth[0].state != duct::rhi::ResourceState::DepthRead ||
        transparentDepth[0].intent != duct::frame_graph::FrameAccessIntent::Read ||
        transparentDepth[0].loadOp != duct::rhi::LoadOp::Load ||
        transparentDepth[0].storeOp != duct::rhi::StoreOp::None) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "scene_transparent must bind scene depth as read-only DepthReadAttachment",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ReadViewportColor(duct::rhi::Device& device,
                                     duct::render_runtime::Instance& runtime,
                                     const duct::render::OutputId& outputId)
    -> duct::Result<ViewportReadback> {
    const auto output = runtime.GetPersistentOutput(outputId);
    if (!output.has_value() || !output->texture.IsValid() || output->extent.width == 0 ||
        output->extent.height == 0) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "ViewportColor output is invalid",
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto fp16 = output->format == duct::rhi::Format::R16G16B16A16_SFloat;
    if (!fp16 && output->format != duct::rhi::Format::R8G8B8A8_UNorm) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "Unexpected ViewportColor readback format",
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto bytesPerPixel = fp16 ? 2 * kBytesPerPixel : kBytesPerPixel;
    const auto viewport = output->texture;
    const auto width = output->extent.width;
    const auto height = output->extent.height;
    const auto rowBytes = static_cast<std::uint64_t>(width) * bytesPerPixel;
    const auto alignment =
        std::max<std::uint64_t>(1, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto rowPitch = (rowBytes + alignment - 1) / alignment * alignment;

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = rowPitch * height;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "forward_transparency_viewport_readback";
    auto readbackBufferResult = device.CreateBuffer(readbackDesc);
    if (readbackBufferResult.IsErr()) {
        return duct::PropagateError(std::move(readbackBufferResult).TakeError(),
                                    "CreateBuffer(readback)");
    }
    const auto readbackBuffer = readbackBufferResult.Unwrap();

    auto fail = [&](ErrorCode code, std::string message) -> duct::Result<ViewportReadback> {
        device.DestroyBuffer(readbackBuffer);
        return duct::Result<ViewportReadback>::Err(code, std::move(message),
                                                   duct::ErrorSubsystem::Rendering);
    };

    duct::rhi::BufferTextureCopyRegion region;
    region.width = width;
    region.height = height;
    region.depth = 1;
    region.bufferRowLength = static_cast<std::uint32_t>(rowPitch / bytesPerPixel);
    auto copy = device.CopyTextureToBuffer(viewport, readbackBuffer, region);
    if (copy.IsErr()) {
        return fail(copy.GetError().Code(), "CopyTextureToBuffer(ViewportColor): " +
                                                std::string(copy.GetError().Message()));
    }

    ViewportReadback image;
    image.width = width;
    image.height = height;
    image.format = output->format;
    image.pixels.assign(static_cast<std::size_t>(readbackDesc.size), std::byte{0});
    auto read = device.ReadBuffer(readbackBuffer, 0, std::span<std::byte>(image.pixels));
    if (read.IsErr()) {
        return fail(read.GetError().Code(),
                    "ReadBuffer(ViewportColor): " + std::string(read.GetError().Message()));
    }
    device.DestroyBuffer(readbackBuffer);
    if (rowPitch != rowBytes) {
        for (std::uint32_t row = 1; row < height; ++row)
            std::copy_n(image.pixels.data() + row * rowPitch, rowBytes,
                        image.pixels.data() + row * rowBytes);
        image.pixels.resize(static_cast<std::size_t>(rowBytes * height));
    }
    return duct::Result<ViewportReadback>::Ok(std::move(image));
}

[[nodiscard]] auto RenderAndReadViewport(
    duct::platform::Platform& platform, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::render_runtime::Instance& runtime,
    duct::render::FrameLifecycle& lifecycle, const duct::scene::CameraView& cameraView,
    const duct::render::ObjectMaskRequest& selection,
    std::vector<duct::render_runtime::ViewRequest> views,
    duct::render_runtime::HdrCubeCapture* capture, const std::function<void()>& afterCaptureSubmit,
    duct::editor::LightingBake* bake, const std::function<void()>& beforeSubmission,
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& appendReadback,
    float deltaSeconds, duct::app::GpuFrameTimer* timer,
    const std::function<void(const duct::frame_graph::Physicalization&,
                             duct::rhi::FrameResourceContext)>& inspectPhysicalization,
    duct::rhi::Format viewportFormat) -> duct::Result<ViewportReadback> {
    (void)platform.PollEvents();

    const bool validateTransparency = views.empty();
    if (views.empty()) {
        views.push_back({
            .outputId = {"forward_transparency.viewport"},
            .frameKind = duct::render::FrameKind::Scene,
            .camera = duct::render_runtime::ViewExternalCamera{.view = cameraView},
            .extent = {.width = kCaptureWidth, .height = kCaptureHeight},
            .clearColor = duct::rhi::ClearColor{},
            .environmentFallback = std::nullopt,
            .objectMask = selection,
        });
    }
    duct::editor::LightingPreview offered;
    if (bake) {
        DUCT_TRY_ASSIGN(offered, bake->PreviewForFrame());
        for (auto& view : views) {
            view.reflectionPreview = offered;
            view.irradianceVolume = bake->IrradianceForFrame();
        }
        capture = bake->Capture();
    }
    if (capture) {
        DUCT_TRY_ASSIGN(auto next, capture->NextViews());
        for (const auto& view : next)
            views.push_back(view.request);
    }
    auto outputSet = MakeViewportOutputSet();
    const auto prototype = outputSet.outputs.front();
    outputSet.outputs.clear();
    for (const auto& view : views) {
        auto output = prototype;
        output.outputId = view.outputId;
        output.extent = view.extent;
        output.format = viewportFormat;
        if (view.captureReflectionRadiance) {
            output.kind = duct::render::OutputKind::Capture;
            output.format = duct::rhi::Format::B8G8R8A8_UNorm;
        }
        outputSet.outputs.push_back(std::move(output));
    }
    const auto readbackOutput = views.front().outputId;
    auto frameResult = BeginRuntimeFrame(lifecycle, std::move(outputSet));
    if (frameResult.IsErr()) {
        return duct::Result<ViewportReadback>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    bool runtimeFrameBegun = false;
    auto abortCpuFrame = [&runtime, &frame, &runtimeFrameBegun, capture, bake,
                          &offered](ErrorCode code,
                                    std::string message) -> duct::Result<ViewportReadback> {
        if (bake || capture) {
            auto aborted =
                bake ? bake->FinishFrame({}, std::nullopt) : capture->FinishFrame(std::nullopt);
            if (aborted.IsErr())
                return duct::Result<ViewportReadback>::Err(std::move(aborted).TakeError());
        }
        if (bake && bake->CanSubmitPreview(offered))
            bake->Fail(duct::Error{code, message, duct::ErrorSubsystem::Rendering});
        duct::Error error{code, std::move(message), duct::ErrorSubsystem::Rendering};
        const auto record = [&](duct::Result<void> cleanup) {
            if (cleanup.IsErr()) {
                error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                return false;
            }
            return true;
        };
        if (runtimeFrameBegun) {
            record(runtime.EndFrame(frame.serial, false));
            runtimeFrameBegun = false;
        }
        const bool prepared =
            frame.lifecycle->State() == duct::render::FrameLifecycleState::SubmissionPrepared;
        if ((prepared || record(frame.lifecycle->Abort(
                             frame.token, duct::render::FrameAbortReason::ValidationFailed))) &&
            record(frame.lifecycle->RetireFrame(frame.serial)))
            record(frame.lifecycle->CancelUnsubmittedFrame(frame.serial));
        return duct::Result<ViewportReadback>::Err(std::move(error));
    };

    auto runtimeBegin = runtime.BeginFrame(frame.snapshot, frame.token);
    if (runtimeBegin.IsErr()) {
        return abortCpuFrame(runtimeBegin.GetError().Code(),
                             "RenderRuntimeInstance::BeginFrame: " +
                                 std::string(runtimeBegin.GetError().Message()));
    }
    runtimeFrameBegun = true;
    auto extract =
        runtime.Extract(frame.snapshot, frame.frameContext, std::move(views), deltaSeconds);
    if (extract.IsErr()) {
        return abortCpuFrame(extract.GetError().Code(),
                             "RenderRuntimeInstance::Extract: " +
                                 std::string(extract.GetError().Message()));
    }

    auto rollbackToken = device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "forward_transparency_physicalization_rollback");
    if (rollbackToken.IsErr()) {
        return abortCpuFrame(rollbackToken.GetError().Code(),
                             "IssueAlreadyCompletedGpuRetirementToken: " +
                                 std::string(rollbackToken.GetError().Message()));
    }

    auto beginRhi = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
    if (beginRhi.IsErr()) {
        return abortCpuFrame(beginRhi.GetError().Code(),
                             "BeginPresentationFrame: " +
                                 std::string(beginRhi.GetError().Message()));
    }
    auto active = std::move(beginRhi).Unwrap();

    std::optional<duct::frame_graph::Physicalization> physicalization;
    auto abortFrame = [&device, &active, &abortCpuFrame, &runtime, &rollbackToken,
                       &physicalization](ErrorCode code,
                                         std::string message) -> duct::Result<ViewportReadback> {
        (void)device.AbortPresentationBatch(std::move(active.batch));
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto abortPhysicalized =
                runtime.AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            if (abortPhysicalized.IsErr()) {
                message += "; AbortPhysicalizedFrame: " +
                           std::string(abortPhysicalized.GetError().Message());
            }
        }
        return abortCpuFrame(code, std::move(message));
    };
    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortFrame(commandListResult.GetError().Code(),
                          "BeginCommandList: " +
                              std::string(commandListResult.GetError().Message()));
    }
    auto* commandList = commandListResult.Unwrap();
    auto commandBegin = commandList->Begin();
    if (commandBegin.IsErr()) {
        return abortFrame(commandBegin.GetError().Code(),
                          "RHICommandList::Begin: " +
                              std::string(commandBegin.GetError().Message()));
    }

    auto acquire = frame.lifecycle->AcquireOutputs(frame.token);
    if (acquire.IsErr()) {
        return abortFrame(acquire.GetError().Code(), "RenderFrameLifecycle::AcquireOutputs: " +
                                                         std::string(acquire.GetError().Message()));
    }
    auto graphBegin = frame.lifecycle->BeginGraphBuild(frame.token);
    if (graphBegin.IsErr()) {
        return abortFrame(graphBegin.GetError().Code(),
                          "RenderFrameLifecycle::BeginGraphBuild: " +
                              std::string(graphBegin.GetError().Message()));
    }

    duct::frame_graph::Graph graph;
    duct::render_runtime::FrameGraphContext graphContext{
        .frameGraph = graph,
        .frameResource = active.frame,
        .acquiredPresentationTargets = active.acquired,
        .unavailablePresentationTargets = active.unavailable,
        .failedPresentationTargets = active.failed,
    };
    auto buildGraph = runtime.BuildFrameGraph(frame.snapshot, frame.frameContext, graphContext);
    if (buildGraph.IsErr()) {
        return abortFrame(buildGraph.GetError().Code(),
                          "RenderRuntimeInstance::BuildFrameGraph: " +
                              std::string(buildGraph.GetError().Message()));
    }

    if (active.acquired.size() != 1U) {
        return abortFrame(ErrorCode::InvalidState,
                          "Forward transparency test requires one acquired presentation target");
    }
    const auto acquired = active.acquired.front();
    auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
        "forward_transparency.primary_presentation_target", acquired.target, acquired.info,
        active.frame);
    if (presentationResource.IsErr()) {
        return abortFrame(presentationResource.GetError().Code(),
                          "Builder::ImportPresentationTarget: " +
                              std::string(presentationResource.GetError().Message()));
    }
    const auto backbuffer = presentationResource.Unwrap();
    auto presentationPass = graph.GetBuilder().BeginPass(
        "forward_transparency.presentation", duct::frame_graph::PassType::Graphics,
        [backbuffer, acquiredInfo = acquired.info](
            duct::frame_graph::ExecuteContext& context) -> duct::Result<void> {
            auto target = context.ResolvePresentationTarget(
                backbuffer, duct::frame_graph::FrameAccessIntent::Write);
            if (target.IsErr()) {
                return duct::PropagateError(std::move(target).TakeError(),
                                            "ResolvePresentationTarget");
            }

            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = target.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;

            auto begin = context.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            return context.commandList.EndRendering();
        });
    if (presentationPass.IsErr()) {
        return abortFrame(presentationPass.GetError().Code(),
                          "Builder::BeginPass(presentation): " +
                              std::string(presentationPass.GetError().Message()));
    }
    auto presentationAttachment = graph.GetBuilder().SetColorAttachment(
        backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    if (presentationAttachment.IsErr()) {
        return abortFrame(presentationAttachment.GetError().Code(),
                          "Builder::SetColorAttachment(presentation): " +
                              std::string(presentationAttachment.GetError().Message()));
    }

    if (capture) {
        auto appended = capture->AppendCommands(graph, active.frame, rollbackToken.Unwrap());
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    if (bake) {
        auto appended = bake->AppendEncoding(graph, active.frame, rollbackToken.Unwrap());
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    if (appendReadback) {
        auto appended = appendReadback(graph);
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    auto compile = graph.Compile();
    if (compile.IsErr()) {
        return abortFrame(compile.GetError().Code(),
                          "FrameGraph::Compile: " + std::string(compile.GetError().Message()));
    }
    auto plan = graph.GetCompilePlan();
    if (plan.IsErr()) {
        return abortFrame(plan.GetError().Code(),
                          "FrameGraph::GetCompilePlan: " + std::string(plan.GetError().Message()));
    }
    if (validateTransparency) {
        auto planValidation = ValidateTransparencyCompilePlan(plan.Unwrap().get());
        if (planValidation.IsErr()) {
            return abortFrame(planValidation.GetError().Code(),
                              std::string(planValidation.GetError().Message()));
        }
    }

    auto physicalize = runtime.PhysicalizeFrameGraph(graph, active.frame, rollbackToken.Unwrap());
    if (physicalize.IsErr()) {
        return abortFrame(physicalize.GetError().Code(),
                          "RenderRuntimeInstance::PhysicalizeFrameGraph: " +
                              std::string(physicalize.GetError().Message()));
    }
    physicalization = std::move(physicalize).Unwrap();
    if (physicalization->IsEmpty()) {
        return abortFrame(
            ErrorCode::InvalidState,
            "Forward transparency product graph returned an empty transient physicalization");
    }

    if (inspectPhysicalization)
        inspectPhysicalization(*physicalization, active.frame);

    std::optional<duct::frame_graph::PassTimestamps> timestamps;
    if (timer) {
        auto begun = timer->BeginFrame(active.frame, *commandList);
        if (begun.IsErr())
            return abortFrame(begun.GetError().Code(), std::string(begun.GetError().Message()));
        timestamps = std::move(begun).Unwrap();
    }
    auto execute = graph.Execute(device, *commandList, *physicalization,
                                 timestamps && timestamps->pool.IsValid() ? &*timestamps : nullptr);
    if (execute.IsErr()) {
        return abortFrame(execute.GetError().Code(),
                          "FrameGraph::Execute: " + std::string(execute.GetError().Message()));
    }
    if (timestamps && timestamps->pool.IsValid()) {
        auto ended = timer->EndFrame(active.frame, *commandList);
        if (ended.IsErr())
            return abortFrame(ended.GetError().Code(), std::string(ended.GetError().Message()));
    }
    auto commandEnd = commandList->End();
    if (commandEnd.IsErr()) {
        return abortFrame(commandEnd.GetError().Code(),
                          "RHICommandList::End: " + std::string(commandEnd.GetError().Message()));
    }

    auto lifecyclePrepare = frame.lifecycle->PrepareSubmission(frame.token);
    if (lifecyclePrepare.IsErr()) {
        return abortFrame(lifecyclePrepare.GetError().Code(),
                          "RenderFrameLifecycle::PrepareSubmission: " +
                              std::string(lifecyclePrepare.GetError().Message()));
    }
    if (beforeSubmission)
        beforeSubmission();
    if (bake && !bake->CanSubmitPreview(offered))
        return abortFrame(ErrorCode::InvalidState, "Bake input changed before submission");
    auto submit = device.SubmitAndPresent(std::move(active.batch), *commandList);
    const auto enterTerminalSafety =
        [&frame](duct::Error error, std::string message) -> duct::Result<ViewportReadback> {
        auto terminal = frame.lifecycle->NotifyDeviceLost(std::move(message));
        if (terminal.IsErr()) {
            error = std::move(error).WithRelated(std::move(terminal).TakeError().WithContext(
                "RenderFrameLifecycle::NotifyDeviceLost failed"));
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    };

    if (submit.IsErr()) {
        if (capture) {
            auto aborted = capture->FinishFrame(std::nullopt);
            if (aborted.IsErr())
                return duct::Result<ViewportReadback>::Err(std::move(aborted).TakeError());
        }
        auto error = std::move(submit).TakeError().WithContext(
            "RHIDevice::SubmitAndPresent failed before GPU submission");
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto physicalizedAbort =
                runtime.AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            if (physicalizedAbort.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(physicalizedAbort)
                        .TakeError()
                        .WithContext("AbortPhysicalizedFrame after unsubmitted RHI failure"));
            }
        }
        auto runtimeAbort = runtime.EndFrame(frame.serial, false);
        const bool runtimeAbortSucceeded = runtimeAbort.IsOk();
        runtimeFrameBegun = false;
        if (runtimeAbort.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(runtimeAbort)
                    .TakeError()
                    .WithContext("RenderRuntimeInstance::EndFrame(false) failed"));
        }
        auto retired = frame.lifecycle->RetireFrame(frame.serial);
        const bool retirementSucceeded = retired.IsOk();
        if (retired.IsErr()) {
            error = std::move(error).WithRelated(std::move(retired).TakeError().WithContext(
                "RenderFrameLifecycle::RetireFrame failed"));
        }
        if (runtimeAbortSucceeded && retirementSucceeded) {
            auto canceled = frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
            if (canceled.IsErr()) {
                error = std::move(error).WithRelated(std::move(canceled).TakeError().WithContext(
                    "RenderFrameLifecycle::CancelUnsubmittedFrame failed"));
                return enterTerminalSafety(std::move(error),
                                           "Unsubmitted integration frame cancellation failed");
            }
        } else {
            return enterTerminalSafety(
                std::move(error),
                "Unsubmitted integration frame cleanup could not prove safe reuse");
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    }
    auto submitOutcome = std::move(submit).Unwrap();
    if (capture || bake) {
        if (const auto* tracked =
                std::get_if<duct::rhi::SubmittedPresentationBatch>(&submitOutcome)) {
            const auto token =
                duct::rhi::GpuRetirementToken{.queue = duct::rhi::GpuQueueClass::Graphics,
                                              .progress = tracked->Progress(),
                                              .frameSerial = active.frame.frameSerial};
            auto finished = bake ? bake->FinishFrame(active.frame, token, offered)
                                 : capture->FinishFrame(token);
            if (finished.IsErr())
                return enterTerminalSafety(std::move(finished).TakeError(),
                                           "Capture readback submission tracking failed");
            if (afterCaptureSubmit)
                afterCaptureSubmit();
        } else {
            if (bake)
                bake->NotifyUntrackableSubmission();
            else
                capture->NotifyUntrackableSubmission();
        }
    }

    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        auto error = std::move(confirm).TakeError().WithContext(
            "RenderFrameLifecycle::ConfirmGpuSubmission failed");
        return enterTerminalSafety(std::move(error),
                                   "GPU submission occurred but lifecycle confirmation failed");
    }

    if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
        if (capture)
            capture->NotifyUntrackableSubmission();
        auto error =
            std::move(*untrackable)
                .TakeError()
                .WithContext("RHIDevice::SubmitAndPresent produced an untrackable GPU submission");
        return enterTerminalSafety(std::move(error), "RHI submission cannot be tracked safely");
    }

    auto submitted = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
    if (physicalization.has_value() && !physicalization->IsEmpty()) {
        auto physicalizedSubmit = runtime.SubmitPhysicalizedFrame(
            active.frame, duct::rhi::GpuRetirementToken{
                              .queue = duct::rhi::GpuQueueClass::Graphics,
                              .progress = submitted.Progress(),
                              .frameSerial = active.frame.frameSerial,
                          });
        if (physicalizedSubmit.IsErr()) {
            auto error = std::move(physicalizedSubmit)
                             .TakeError()
                             .WithContext("SubmitPhysicalizedFrame after RHI submission");
            return enterTerminalSafety(
                std::move(error),
                "Physicalized Forward frame submission could not be tracked safely");
        }
        physicalization.reset();
    }

    auto runtimeEnd = runtime.EndFrame(frame.serial, true);
    if (runtimeEnd.IsErr()) {
        auto error = std::move(runtimeEnd)
                         .TakeError()
                         .WithContext("RenderRuntimeInstance::EndFrame(true) failed after GPU "
                                      "submission confirmation");
        return enterTerminalSafety(std::move(error),
                                   "Runtime state commit failed after GPU submission confirmation");
    }
    runtimeFrameBegun = false;

    auto targetOutcomes = std::move(submitted).TakeTargetOutcomes();
    if (targetOutcomes.size() != 1U) {
        return enterTerminalSafety(
            duct::Error(duct::ErrorCode::InvalidState,
                        "RHI submission returned an invalid primary-target outcome set",
                        duct::ErrorSubsystem::Rendering),
            "RHI submission target facts cannot be tracked safely");
    }
    auto& primaryOutcome = targetOutcomes.front();
    const auto outcomeTarget =
        std::visit([](const auto& fact) { return fact.target; }, primaryOutcome);
    if (outcomeTarget != primaryTarget) {
        return enterTerminalSafety(
            duct::Error(duct::ErrorCode::InvalidState,
                        "RHI submission returned a foreign primary-target outcome",
                        duct::ErrorSubsystem::Rendering),
            "RHI submission target identity cannot be tracked safely");
    }

    const bool wasPresented = std::holds_alternative<duct::rhi::PresentedTarget>(primaryOutcome);
    if (wasPresented) {
        auto present = frame.lifecycle->Present();
        if (present.IsErr()) {
            return duct::PropagateError(std::move(present).TakeError(),
                                        "RenderFrameLifecycle::Present");
        }
    }
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::PropagateError(std::move(retire).TakeError(),
                                    "RenderFrameLifecycle::RetireFrame");
    }

    if (auto* presentFailed = std::get_if<duct::rhi::FailedPresentationTarget>(&primaryOutcome)) {
        auto error = std::move(presentFailed->failure)
                         .WithContext("RHIDevice::SubmitAndPresent failed during Present after GPU "
                                      "submission");
        if (error.Code() == ErrorCode::DeviceLost) {
            return enterTerminalSafety(std::move(error), "RHI Present reported device lost");
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    }

    device.WaitIdle();
    auto gpuRetired = frame.lifecycle->MarkGpuFenceRetired(frame.serial);
    if (gpuRetired.IsErr()) {
        return duct::PropagateError(std::move(gpuRetired).TakeError(),
                                    "RenderFrameLifecycle::MarkGpuFenceRetired");
    }
    return ReadViewportColor(device, runtime, readbackOutput);
}

[[nodiscard]] auto ReadPixel(const ViewportReadback& image, std::uint32_t x, std::uint32_t y)
    -> Rgba8 {
    const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * kBytesPerPixel;
    return Rgba8{
        .r = std::to_integer<std::uint8_t>(image.pixels[offset + 0]),
        .g = std::to_integer<std::uint8_t>(image.pixels[offset + 1]),
        .b = std::to_integer<std::uint8_t>(image.pixels[offset + 2]),
        .a = std::to_integer<std::uint8_t>(image.pixels[offset + 3]),
    };
}

void WriteTemporalEvidence(const char* name, std::span<const std::byte> data) {
    using namespace duct;
    const auto root = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    if (root.Unwrap()) {
        const auto written =
            tests::rendering::detail::WriteEvidenceBytes(*root.Unwrap(), name, data);
        ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    }
}

} // namespace duct::tests::rendering::forward_fixture

auto duct::tests::rendering::DrawIrradianceProductFrame(
    GpuWindowTestContext& context, ForwardGpuScene& scene, const duct::scene::CameraView& camera,
    duct::editor::LightingBake& bake,
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& inspect)
    -> duct::Result<void> {
    std::vector<render_runtime::ViewRequest> views{
        {.outputId = {"irradiance.product"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = {64, 64}}};
    DUCT_TRY_ASSIGN([[maybe_unused]] auto image,
                    forward_fixture::RenderAndReadViewport(
                        *context.platform, *context.device, context.primaryPresentationTarget,
                        *scene.runtime, *scene.lifecycle, camera, {}, std::move(views), nullptr, {},
                        &bake, {}, inspect));
    return duct::Result<void>::Ok();
}
