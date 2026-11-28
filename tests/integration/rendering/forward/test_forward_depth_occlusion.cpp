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
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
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

namespace ao_contract {
using namespace duct;
using namespace duct::rhi;

struct Sample {
    math::float4 albedo{1, 1, 1, 1};
    float roughness = 0.5F;
    float emissive = 0.0F;
    float ambient = 1.0F;
    bool specular = false;
    bool direct = false;
    bool screenAO = true;
    bool transparent = false;
    render::IndirectLightingView mode = render::IndirectLightingView::Normal;
};

struct Readback {
    std::vector<float> scalar;
    std::array<float, 3> grey;
};

class ForwardScreenOcclusion : public tests::rendering::RhiResourceContract {
  protected:
    void SetUp() override {
        auto setup = tests::rendering::CreateGpuWindowTestContext({
            .windowTitle = "Forward screen occlusion",
            .width = 64,
            .height = 64,
            .validationPolicy = ValidationPolicy::Required,
            .preferredBackend = kBackend,
            .surfaceIntent = kSurfaceIntent,
            .indexedTable = duct::rhi::IndexedTableReservation{},
        });
        ASSERT_EQ(setup.status, tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
        auto& context = setup.context;
        ASSERT_TRUE(context.adapter.has_value());
        EXPECT_NE(context.adapter->type, AdapterType::Software);
        std::cout << "Forward AO adapter: " << context.adapter->name << '\n';
        gpu_ = std::move(context.gpuRuntime);
        platform_ = std::move(context.platform);
        window_ = std::move(context.window);
        device_ = std::move(context.device);
        target_ = context.primaryPresentationTarget;
        diagnostics_.Arm(*device_, kBackend);
        if constexpr (kBackend == Backend::D3D12) {
            EXPECT_TRUE(device_->GetValidationDiagnostics()->CaptureReport().HasFacility(
                ValidationFacility::D3D12GpuBasedValidation));
        }
    }

    void TearDown() override {
        if (lease_.Group().IsValid())
            gpu_->CancelIndexedVersion(std::move(lease_));
        if (gpu_) {
            device_->WaitIdle();
            gpu_.reset();
        }
        RhiResourceContract::TearDown();
    }

    auto Render(std::span<const Sample> samples, std::size_t greyIndex) -> Result<Readback> {
        DUCT_TRY_ASSIGN(auto library, shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR));
        const auto load = [&](const char* variant, shader::Stage stage) {
            return library.FindVariantStage({{"scene_renderer.forward"}, variant, {"main"}}, stage,
                                            kBackend);
        };
        DUCT_TRY_ASSIGN(const auto vs, load("standard_pbr", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(const auto fs, load("indirect_debug", shader::Stage::Fragment));
        const auto module = [&](const shader::Package& pkg,
                                ShaderStage stage) -> Result<ShaderHandle> {
            DUCT_TRY_ASSIGN(auto handle,
                            device_->CreateShaderModule({.format = pkg.bytecode.format,
                                                         .stage = stage,
                                                         .bytecode = pkg.bytecode.bytes}));
            shaders_.push_back(handle);
            return Result<ShaderHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto vertex, module(vs, ShaderStage::Vertex));
        DUCT_TRY_ASSIGN(const auto fragment, module(fs, ShaderStage::Fragment));
        auto reflection = fs.reflection;
        reflection.pushConstants = vs.reflection.pushConstants;
        const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
        constexpr std::array<std::string_view, 3> groups{"Frame", "SceneResources", "Environment"};
        std::array<const shader::PipelineLayoutGroup*, groups.size()> schemas{};
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto found = std::ranges::find_if(
                layout.groups, [&](const auto& group) { return group.group.value == groups[i]; });
            if (found == layout.groups.end())
                return Result<Readback>::Err(ErrorCode::InvalidData,
                                             "Missing Forward test bind group",
                                             ErrorSubsystem::Rendering);
            schemas[i] = &*found;
            if (i == 1) {
                using gpu_runtime::MaterialRowHandle;
                DUCT_TRY_ASSIGN(auto table,
                                gpu_->EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                 MaterialRowHandle::kCapacity));
                tableLayout_ = table;
                continue;
            }
            std::vector<BindGroupLayoutEntry> entries;
            for (const auto& r : found->resources)
                entries.push_back(
                    {.binding = r.slot, .type = r.type, .stages = r.stages, .count = r.count});
            DUCT_TRY_ASSIGN(auto group, device_->CreateBindGroupLayout({.bindings = entries}));
            bindGroupLayouts_.push_back(group);
        }
        const std::array drawLayouts{bindGroupLayouts_[0], tableLayout_, bindGroupLayouts_[1]};
        const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 64};
        DUCT_TRY_ASSIGN(const auto bindings,
                        device_->CreatePipelineLayout(
                            {.bindGroupLayouts = drawLayouts, .pushConstantRanges = {&push, 1}}));
        layouts_.push_back(bindings);
        constexpr std::array attributes{
            VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x3, .offset = 0},
            VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x3, .offset = 12},
            VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x2, .offset = 24},
            VertexAttributeDesc{.location = 3, .format = VertexFormat::Float32x4, .offset = 32},
            VertexAttributeDesc{.location = 4, .format = VertexFormat::Float32x2, .offset = 48},
            VertexAttributeDesc{.location = 5, .format = VertexFormat::Float32x4, .offset = 56}};
        const std::array vertexLayouts{
            VertexBufferLayoutDesc{.stride = 72, .attributes = attributes},
            render_pipeline_forward::MaterialSelectorInput(7)};
        const auto createPipeline = [&](Format format) -> Result<PipelineHandle> {
            DUCT_TRY_ASSIGN(auto pipeline,
                            device_->CreateGraphicsPipeline({.vertexShader = vertex,
                                                             .fragmentShader = fragment,
                                                             .pipelineLayout = bindings,
                                                             .colorAttachmentFormat = format,
                                                             .vertexBuffers = vertexLayouts,
                                                             .cullMode = CullMode::None}));
            pipelines_.push_back(pipeline);
            return Result<PipelineHandle>::Ok(pipeline);
        };
        constexpr auto scalarFormat = Format::R32_SFloat;
        constexpr auto rgbFormat = Format::R16G16B16A16_SFloat;
        DUCT_TRY_ASSIGN(const auto scalarPipeline, createPipeline(scalarFormat));
        DUCT_TRY_ASSIGN(const auto rgbPipeline, createPipeline(rgbFormat));

        const auto width = static_cast<std::uint32_t>(samples.size());
        const auto alignment = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
        const auto pitch =
            static_cast<std::uint32_t>((width * 4 + alignment - 1) / alignment * alignment);
        const auto staging = Buffer({.size = pitch,
                                     .usage = BufferUsage::TransferSrc,
                                     .memoryUsage = MemoryUsage::CpuToGpu});
        const auto texture = [&](const TextureDesc& desc) -> Result<TextureHandle> {
            DUCT_TRY_ASSIGN(auto handle, device_->CreateTexture(desc));
            textures_.push_back(handle);
            return Result<TextureHandle>::Ok(handle);
        };
        const auto sampled = [&](std::uint32_t rgba, std::uint32_t columns = 1,
                                 bool cube = false) -> Result<TextureHandle> {
            DUCT_TRY_ASSIGN(auto handle,
                            texture({.width = columns,
                                     .height = 1,
                                     .arrayLayers = cube ? 6U : 1U,
                                     .format = Format::R8G8B8A8_UNorm,
                                     .dimension = cube ? TextureDimension::TextureCube
                                                       : TextureDimension::Texture2D,
                                     .usage = TextureUsage::Sampled | TextureUsage::TransferDst}));
            const std::vector pixels(columns, rgba);
            DUCT_TRY(device_->WriteBuffer(staging, 0, std::as_bytes(std::span{pixels})));
            for (std::uint32_t face = 0; face < (cube ? 6U : 1U); ++face)
                DUCT_TRY(device_->CopyBufferToTexture(staging, handle,
                                                      {.bufferRowLength = pitch / 4,
                                                       .subresource = {0, face},
                                                       .width = columns,
                                                       .height = 1}));
            return Result<TextureHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto white, sampled(0xffffffffU));
        DUCT_TRY_ASSIGN(const auto ao, sampled(0xff000099U));
        DUCT_TRY_ASSIGN(const auto gtao, sampled(0xff000066U, width));
        DUCT_TRY_ASSIGN(const auto blackCube, sampled(0xff000000U, 1, true));
        DUCT_TRY_ASSIGN(const auto whiteCube, sampled(0xffffffffU, 1, true));
        DUCT_TRY_ASSIGN(const auto lut, sampled(0xff00ff00U)); // Specular BRDF is f*0+1.
        DUCT_TRY_ASSIGN(const auto sampler,
                        gpu_->AcquireSampler({.addressU = AddressMode::ClampToEdge,
                                              .addressV = AddressMode::ClampToEdge}));
        constexpr auto uniformBytes = [](std::size_t bytes) {
            constexpr std::size_t alignment = 256; // D3D12 CBV alignment.
            return (bytes + alignment - 1) / alignment * alignment;
        };
        const auto uniform = [&](const auto& value) -> Result<BufferHandle> {
            const auto buffer = Buffer({.size = uniformBytes(sizeof(value)),
                                        .usage = BufferUsage::Uniform,
                                        .memoryUsage = MemoryUsage::CpuToGpu});
            DUCT_TRY(device_->WriteBuffer(buffer, 0, std::as_bytes(std::span{&value, 1})));
            return Result<BufferHandle>::Ok(buffer);
        };
        DUCT_TRY_ASSIGN(const auto zero, uniform(std::array<float, 64>{}));
        const auto group = [&](std::size_t index, BufferHandle ubo,
                               auto images) -> Result<BindGroupHandle> {
            DUCT_TRY_ASSIGN(auto handle, device_->AllocateBindGroup(drawLayouts[index]));
            bindGroups_.push_back(handle);
            std::vector<BindGroupWrite> writes;
            for (const auto& r : schemas[index]->resources) {
                auto& w = writes.emplace_back();
                w.bindGroup = handle;
                w.binding = r.slot;
                w.type = r.type;
                if (r.type == BindingType::UniformBuffer)
                    w.buffer = {
                        .buffer = r.slot == 0 ? ubo : zero,
                        .range = index == 0 && r.slot == 0
                                     ? uniformBytes(sizeof(render_pipeline_forward::FrameUniforms))
                                     : 256};
                else
                    w.image = {.texture = images(r.slot), .sampler = sampler};
            }
            DUCT_TRY(device_->UpdateBindGroup(writes));
            return Result<BindGroupHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto environment, group(2, zero, [&](std::uint32_t slot) {
                            return slot == 3 ? whiteCube : (slot == 4 ? lut : blackCube);
                        }));

        using gpu_runtime::BindlessResourceKind;
        using gpu_runtime::MaterialRowHandle;
        DUCT_TRY_ASSIGN(auto whiteSlot,
                        gpu_->AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture}));
        DUCT_TRY_ASSIGN(auto aoSlot,
                        gpu_->AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture}));
        DUCT_TRY_ASSIGN(auto samplerSlot,
                        gpu_->AllocateBindlessSlot({.kind = BindlessResourceKind::Sampler}));
        DUCT_TRY(gpu_->UpdateBindlessSlot(whiteSlot, {white}));
        DUCT_TRY(gpu_->UpdateBindlessSlot(aoSlot, {ao}));
        DUCT_TRY(gpu_->UpdateSamplerPair(samplerSlot, sampler, sampler));
        const std::array dependencies{whiteSlot, aoSlot, samplerSlot};
        struct Draw {
            BindGroupHandle frame;
            MaterialRowHandle material;
        };
        struct MaterialRow {
            std::array<math::float4, 14> uniforms{};
            std::array<std::uint32_t, 12> indices{};
        };
        static_assert(sizeof(MaterialRow) == MaterialRowHandle::kStride);
        std::vector<Draw> draws;
        for (const auto& s : samples) {
            render_pipeline_forward::FrameUniforms frame;
            frame.cameraPosition = {std::sqrt(15.0F), 0, 1, 0}; // At clip centre NdotV = .25.
            frame.lightDirectionIntensity = {0, 0, 1, s.direct ? 1.0F : 0.0F};
            frame.lightColorAmbient = {1, 1, 1, s.specular || s.direct ? 0.0F : s.ambient};
            frame.environmentFlags[0] = s.specular ? 1U : 0U;
            frame.environmentFlags[1] = static_cast<std::uint32_t>(s.mode);
            frame.environmentFlags[3] =
                s.screenAO ? render_pipeline_forward::kHasScreenSpaceAO : 0U;
            MaterialRow material;
            material.uniforms[0] = s.albedo;
            material.uniforms[1] = {s.emissive, s.emissive, s.emissive, 0.0F};
            material.uniforms[2] = {0.0F, s.roughness, 1.0F, 0.0F};
            material.uniforms[3].y = s.transparent ? 2.0F : 0.0F;
            std::fill_n(material.indices.begin(), 4, whiteSlot.index);
            material.indices[4] = aoSlot.index;
            std::fill_n(material.indices.begin() + 5, 5, samplerSlot.index);
            DUCT_TRY_ASSIGN(auto row, gpu_->AllocateIndexedRow());
            DUCT_TRY(
                gpu_->WriteIndexedRow(row, std::as_bytes(std::span{&material, 1}), dependencies));
            DUCT_TRY_ASSIGN(const auto frameUbo, uniform(frame));
            DUCT_TRY_ASSIGN(const auto f, group(0, frameUbo, [&](std::uint32_t slot) {
                                return slot == 7 ? gtao : white;
                            }));
            draws.push_back({f, row});
        }
        std::array<std::array<float, 18>, 3> verts{};
        verts[0][0] = verts[0][1] = -1.0F;
        verts[1][0] = -1.0F;
        verts[1][1] = 3.0F;
        verts[2][0] = 3.0F;
        verts[2][1] = -1.0F;
        for (auto& v : verts) {
            v[5] = v[8] = v[11] = 1.0F;
            std::fill(v.begin() + 14, v.end(), 1.0F);
        }
        const auto mesh = Buffer({.size = sizeof(verts),
                                  .usage = BufferUsage::Vertex,
                                  .memoryUsage = MemoryUsage::CpuToGpu});
        DUCT_TRY(device_->WriteBuffer(mesh, 0, std::as_bytes(std::span{verts})));
        const auto readback = [&](std::uint32_t rowPitch) {
            return Buffer({.size = rowPitch,
                           .usage = BufferUsage::TransferDst,
                           .memoryUsage = MemoryUsage::GpuToCpu});
        };
        const auto target = [&](Format format, std::uint32_t columns) {
            return texture({.width = columns,
                            .height = 1,
                            .format = format,
                            .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                            .optimizedClearValue = TextureOptimizedClearValue{}});
        };
        const auto rgbPitch =
            static_cast<std::uint32_t>((8 + alignment - 1) / alignment * alignment);
        const auto scalarReadback = readback(pitch);
        const auto rgbReadback = readback(rgbPitch);
        DUCT_TRY_ASSIGN(const auto color, target(scalarFormat, width));
        DUCT_TRY_ASSIGN(const auto rgb, target(rgbFormat, 1));
        auto* cmd = BeginCommands();
        if (!cmd)
            return Result<Readback>::Err(ErrorCode::InvalidState,
                                         "AO fixture could not begin commands",
                                         ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(const auto active, device_->GetFrameResourceContext());
        DUCT_TRY_ASSIGN(const auto buffers, gpu_->GetIndexedVersionBuffers(active));
        DUCT_TRY_ASSIGN(lease_, gpu_->PrepareIndexedVersion(active));
        ResourceBarrierDesc barrier{.kind = ResourceBarrierKind::Buffer,
                                    .buffer = buffers.records,
                                    .before = ResourceState::Common,
                                    .after = ResourceState::CopyDst};
        DUCT_TRY(cmd->TransitionResources({&barrier, 1}));
        DUCT_TRY(gpu_->EncodeIndexedCopies(lease_, *cmd));
        barrier.before = ResourceState::CopyDst;
        barrier.after = ResourceState::ShaderRead;
        DUCT_TRY(cmd->TransitionResources({&barrier, 1}));
        const auto model = math::float4x4::Identity();
        const auto record = [&](TextureHandle textureHandle, Format format, PipelineHandle pipeline,
                                std::span<const Draw> drawGroups) -> Result<void> {
            DUCT_TRY(cmd->BeginRendering(
                {.colorAttachment = {.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                                .texture = textureHandle},
                                     .format = format,
                                     .finalState = ResourceState::CopySrc},
                 .renderWidth = static_cast<std::uint32_t>(drawGroups.size()),
                 .renderHeight = 1}));
            DUCT_TRY(cmd->SetPipeline(pipeline));
            DUCT_TRY(cmd->SetVertexBuffer(mesh));
            DUCT_TRY(cmd->SetBindGroup(1, bindings, lease_.Group()));
            DUCT_TRY(cmd->SetBindGroup(2, bindings, environment));
            DUCT_TRY(cmd->PushConstants(bindings, ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{&model, 1})));
            for (std::uint32_t x = 0; x < drawGroups.size(); ++x) {
                DUCT_TRY(cmd->SetViewport({.x = static_cast<float>(x), .width = 1, .height = 1}));
                DUCT_TRY(
                    cmd->SetScissor({.x = static_cast<std::int32_t>(x), .width = 1, .height = 1}));
                DUCT_TRY(cmd->SetBindGroup(0, bindings, drawGroups[x].frame));
                DUCT_TRY(cmd->SetVertexBufferAt(2, gpu_->IndexedSelectorBuffer(),
                                                std::uint64_t{drawGroups[x].material.index} *
                                                    sizeof(std::uint32_t)));
                DUCT_TRY(cmd->Draw(3));
            }
            return cmd->EndRendering();
        };
        DUCT_TRY(record(color, scalarFormat, scalarPipeline, draws));
        DUCT_TRY(cmd->CopyTextureToBuffer(color, scalarReadback, pitch));
        DUCT_TRY(record(rgb, rgbFormat, rgbPipeline, std::span{draws}.subspan(greyIndex, 1)));
        DUCT_TRY(cmd->CopyTextureToBuffer(rgb, rgbReadback, rgbPitch));
        DUCT_TRY_ASSIGN(const auto surface, device_->GetPresentationTargetInfo(target_));
        DUCT_TRY(cmd->BeginRendering(
            {.colorAttachment = {.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_},
                                 .format = surface.colorFormat,
                                 .finalState = ResourceState::Present},
             .renderWidth = surface.width,
             .renderHeight = surface.height}));
        DUCT_TRY(cmd->EndRendering());
        DUCT_TRY(cmd->End());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *cmd);
        batch_.reset();
        DUCT_TRY(tests::rendering::ConsumeSubmitAndPresentOutcome(std::move(submitted)));
        DUCT_TRY(gpu_->SubmitIndexedVersion(std::move(lease_),
                                            {.progress = device_->GetLastSubmittedGpuProgress(),
                                             .frameSerial = active.frameSerial}));
        device_->WaitIdle();
        Readback result{.scalar = std::vector<float>(width)};
        DUCT_TRY(device_->ReadBuffer(scalarReadback, 0,
                                     std::as_writable_bytes(std::span{result.scalar})));
        std::array<std::uint16_t, 4> half;
        DUCT_TRY(device_->ReadBuffer(rgbReadback, 0, std::as_writable_bytes(std::span{half})));
        for (std::size_t channel = 0; channel < result.grey.size(); ++channel)
            result.grey[channel] = math::HalfBitsToFloat(half[channel]);
        return Result<Readback>::Ok(std::move(result));
    }

  private:
    std::unique_ptr<gpu_runtime::Runtime> gpu_;
    gpu_runtime::IndexedVersionLease lease_;
    BindGroupLayoutHandle tableLayout_;
};

TEST_F(ForwardScreenOcclusion, RealFragmentShaderReadbackSeparatesIndirectAndDirectTerms) {
    constexpr auto aoOnly = render::IndirectLightingView::AOOnly;
    // This diffuse input leaves room below the tolerance even with FP16 store truncation.
    constexpr float neutralAmbient = 0.75F;
    constexpr float neutralDiffuse = neutralAmbient * 0.5F;
    constexpr std::array samples{
        Sample{.mode = aoOnly},
        Sample{.screenAO = false, .mode = aoOnly},
        Sample{.transparent = true, .mode = aoOnly},
        Sample{.albedo = {1, 0, 0, 1}},
        Sample{.albedo = {0.5F, 0.5F, 0.5F, 1}, .ambient = neutralAmbient},
        Sample{.roughness = 0.2F, .specular = true},
        Sample{.roughness = 0.8F, .specular = true},
        Sample{.roughness = 0.8F, .specular = true, .screenAO = false},
        Sample{.direct = true},
        Sample{.direct = true, .screenAO = false},
        Sample{.emissive = 0.25F, .mode = render::IndirectLightingView::IndirectOff},
        Sample{.emissive = 0.25F,
               .screenAO = false,
               .mode = render::IndirectLightingView::IndirectOff},
    };
    const auto result = Render(samples, 4);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& v = result.Unwrap().scalar;
    constexpr float tolerance = 2e-4F;
    EXPECT_NEAR(v[0], 0.4F, tolerance); // min(0.6, 0.4), not their product.
    EXPECT_NEAR(v[1], 0.6F, tolerance);
    EXPECT_EQ(v[2], v[1]);
    EXPECT_NEAR(v[3], 0.822968F, tolerance);
    EXPECT_NEAR(v[4] / neutralDiffuse, 0.590243F, tolerance);
    for (std::size_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(result.Unwrap().grey[channel] / neutralDiffuse, 0.590243F, tolerance)
            << channel;
    EXPECT_NEAR(v[5], 0.270908F, tolerance);
    EXPECT_NEAR(v[6], 0.399822F, tolerance);
    EXPECT_NEAR(v[7], 0.6F, tolerance);
    EXPECT_GT(v[8], 0.01F);
    EXPECT_EQ(v[8], v[9]);
    EXPECT_FLOAT_EQ(v[10], 0.25F);
    EXPECT_EQ(v[10], v[11]);
    std::cout << "Forward AO FP32: min=" << v[0] << " red=" << v[3]
              << " grey=" << v[4] / neutralDiffuse << " smooth=" << v[5] << " rough=" << v[6]
              << " direct=" << v[8] << " emissive=" << v[10] << '\n';
    const auto& rgb = result.Unwrap().grey;
    std::cout << "Forward AO neutral RGB (RGBA16F): " << rgb[0] / neutralDiffuse << ' '
              << rgb[1] / neutralDiffuse << ' ' << rgb[2] / neutralDiffuse << '\n';
}
} // namespace ao_contract

TEST_F(ForwardDepthNormal, CoverageDepthAndViewNormalMatchUnderBothProjections) {
    using namespace duct;
    ASSERT_TRUE(Prepare(127, true, {}, 0, true).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = false; });
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    auto camera = MakeExternalCameraView().Unwrap();
    render_runtime::ViewRequest view{.outputId = {"prepass.main"},
                                     .camera = render_runtime::ViewExternalCamera{camera},
                                     .indirectLightingView = render::IndirectLightingView::AOOnly,
                                     .extent = {128, 128}};
    for (bool perspective : {false, true}) {
        SCOPED_TRACE(perspective ? "rotated perspective" : "orthographic");
        if (perspective) {
            camera.cameraPosition = {.4F, .6F, 4};
            camera.viewMatrix =
                float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
            camera.projectionMatrix = float4x4::TryPerspective(.8F, 1, .1F, 20).Unwrap();
            camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
            view.camera = render_runtime::ViewExternalCamera{camera};
            view.extent = {112, 96};
        }
        view.enableDepthNormalPrepass = false;
        const auto reference = Read({view});
        ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
        view.enableDepthNormalPrepass = true;
        auto unlit = view;
        unlit.outputId = {"prepass.preview"};
        unlit.extent = {64, 48};
        unlit.enableDepthNormalPrepass = false;
        if (perspective) {
            const auto abandoned = Read({view, unlit}, true);
            ASSERT_TRUE(abandoned.IsErr());
            EXPECT_EQ(abandoned.GetError().Code(), ErrorCode::OperationCancelled);
        }
        const auto rendered = Read({view, unlit});
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        EXPECT_EQ(reference.Unwrap().viewport.pixels, rendered.Unwrap().viewport.pixels);

        const auto expected = camera.viewMatrix * float4{0, 0, 1, 0};
        const float3 expectedNormal{expected.x, expected.y, expected.z};
        std::size_t covered = 0, coverageErrors = 0, depthErrors = 0;
        float worstNormal = 0, worstUnit = 0;
        for (std::size_t i = 0; i < rendered.Unwrap().pixels.size(); ++i) {
            const auto got = rendered.Unwrap().pixels[i];
            const auto baseline = reference.Unwrap().pixels[i];
            const auto alpha = got.normal >> 24;
            const bool expectedCoverage = std::bit_cast<float>(baseline.depth) < 1.0F;
            coverageErrors += alpha != (expectedCoverage ? 255U : 0U);
            depthErrors += baseline.depth != got.depth;
            if (!expectedCoverage)
                continue;
            ++covered;
            const auto n = render_pipeline_forward::DecodeSceneViewNormal(
                {static_cast<std::uint8_t>(got.normal), static_cast<std::uint8_t>(got.normal >> 8),
                 static_cast<std::uint8_t>(got.normal >> 16), static_cast<std::uint8_t>(alpha)});
            ASSERT_TRUE(n.has_value()) << "pixel " << i;
            worstNormal = (std::max)(worstNormal, math::Length(*n - expectedNormal));
            worstUnit = (std::max)(worstUnit, std::abs(math::Length(*n) - 1.0F));
        }
        std::printf(
            "[DEPTH_NORMAL] %s coverage=%zu mismatches=%zu depth=%zu max_l2=%.8g unit=%.8g\n",
            perspective ? "perspective" : "orthographic", covered, coverageErrors, depthErrors,
            worstNormal, worstUnit);
        EXPECT_GT(covered, 100U);
        EXPECT_EQ(coverageErrors, 0U);
        EXPECT_EQ(depthErrors, 0U);
        EXPECT_LE(worstNormal, .002F);
        EXPECT_LE(worstUnit, 1e-5F);
    }
}

TEST_F(ForwardDepthNormal, MaskedAndFarPlaneCoverageRejectHolesAndIgnoreNormalMaps) {
    using namespace duct;
    ASSERT_TRUE(Prepare(127, true, {}, 0, true).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = false; });
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    auto& world = scene_->world;
    auto& scene = scene_->scene;
    world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& renderer) { renderer.visible = false; });

    const AssetId opaqueMesh{0xa210, 1}, maskedMesh{0xa210, 2};
    const float3 localNormal{.22F, -.3F, 1};
    RegisterMesh(scene_->resources, scene_->assets, opaqueMesh, "/prepass/solid.mesh",
                 MakeQuadMesh(-.18F, .18F, -.13F, .13F, localNormal));
    std::vector<StaticMeshVertex> vertices{
        {{-.3F, -.2F, 0}, localNormal, {}, {1, 0, 0, 1}, {0, 0}, {1, 1, 1, .5F}},
        {{.3F, -.2F, 0}, localNormal, {}, {1, 0, 0, 1}, {1, 0}, {1, 1, 1, .5F}},
        {{.3F, .2F, 0}, localNormal, {}, {1, 0, 0, 1}, {1, 1}, {1, 1, 1, .5F}},
        {{-.3F, .2F, 0}, localNormal, {}, {1, 0, 0, 1}, {0, 1}, {1, 1, 1, .5F}},
    };
    RegisterMesh(scene_->resources, scene_->assets, maskedMesh, "/prepass/masked.mesh",
                 MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                              std::vector<MeshResource::SubMesh>{{0, 6, 0}}));
    const AssetId cutout{0xa210, 3}, bump{0xa210, 4};
    const auto texture = [&](AssetId id, const char* path, std::uint32_t width,
                             resource::TextureFormat format, std::vector<std::byte> bytes) {
        const auto loaded = scene_->resources.RegisterLoaded(
            path, resource::TextureResource(width, 1, format, std::move(bytes), 1));
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto registered = scene_->assets.RegisterAsset(
            id, path, resource::Traits<resource::TextureResource>::GetTypeHash());
        ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    };
    using B = std::byte;
    texture(cutout, "/prepass/cutout.texture", 2, resource::TextureFormat::R8G8B8A8_SRGB,
            {B{255}, B{255}, B{255}, B{255}, B{255}, B{255}, B{255}, B{0}});
    texture(bump, "/prepass/bump.texture", 1, resource::TextureFormat::R8G8B8A8_UNorm,
            {B{240}, B{128}, B{180}, B{255}});

    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = cutout;
    slots.baseColorMap.sampling.texCoord = 1;
    slots.baseColorMap.sampling.transform = {.offset = {.25F, 0}, .scale = {.5F, 1}};
    slots.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    slots.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    const AssetId solid{0xa210, 5}, mask{0xa210, 6}, bumped{0xa210, 7};
    const auto material = [&](AssetId id, const char* path, auto mode,
                              resource::MaterialTextureSlots tex) {
        const auto loaded = scene_->resources.RegisterLoaded(
            path, MaterialResource({.6F, .3F, .15F, 1}, 0, .5F, 1, {}, tex, mode, .5F, true));
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto registered = scene_->assets.RegisterAsset(
            id, path, resource::Traits<MaterialResource>::GetTypeHash());
        ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    };
    material(solid, "/prepass/solid.mat", MaterialAlphaMode::Opaque, {});
    material(mask, "/prepass/mask.mat", MaterialAlphaMode::Mask, slots);
    resource::MaterialTextureSlots bumpedSlots;
    bumpedSlots.normalMap.texture.assetId = bump;
    material(bumped, "/prepass/bump.mat", MaterialAlphaMode::Opaque, bumpedSlots);

    const auto place = [&](AssetId mesh, AssetId mat, scene::Transform pose) {
        const auto entity = scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene.SetTransform(entity, pose).IsOk());
        auto& renderer = world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = mesh;
        renderer.materials = {{mat}};
        return entity;
    };
    const scene::Transform mirror{.position = {.44F, .45F, 0}, .scale = {-1.3F, .7F, 1.2F}};
    const scene::Transform back{.position = {.44F, -.4F, 0},
                                .rotation =
                                    math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()};
    const auto mirrorEntity = place(opaqueMesh, solid, mirror);
    place(opaqueMesh, solid, back);
    // With ortho near=1, far=17 and eye.z=5, z=-12 maps to the exact clear depth.
    place(opaqueMesh, solid, {.position = {-.45F, -.63F, -12}});
    place(opaqueMesh, solid, {.position = {-.45F, .63F, 4.125F}});
    place(maskedMesh, mask, {.position = {-.45F, .12F, -11.9999F}});

    auto camera = MakeExternalCameraView().Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, 1, 17);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    render_runtime::ViewRequest view{.outputId = {"prepass.mask"},
                                     .camera = render_runtime::ViewExternalCamera{camera},
                                     .extent = {128, 128}};
    const auto reference = Read({view});
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    view.enableDepthNormalPrepass = true;
    const auto prepass = Read({view});
    ASSERT_TRUE(prepass.IsOk()) << FormatError(prepass.GetError());
    EXPECT_EQ(prepass.Unwrap().viewport.pixels, reference.Unwrap().viewport.pixels);
    std::size_t coverageErrors = 0, depthErrors = 0, farCovered = 0;
    for (std::size_t i = 0; i < prepass.Unwrap().pixels.size(); ++i) {
        const auto baseline = reference.Unwrap().pixels[i];
        const auto got = prepass.Unwrap().pixels[i];
        const auto z = std::bit_cast<float>(baseline.depth);
        coverageErrors += (got.normal >> 24) != (z < 1.0F ? 255U : 0U);
        depthErrors += got.depth != baseline.depth;
        farCovered += (got.normal >> 24) == 255U && z >= (65534.0F / 65535.0F);
    }
    EXPECT_EQ(coverageErrors, 0U);
    EXPECT_EQ(depthErrors, 0U);
    EXPECT_GT(farCovered, 100U) << "alpha == cutoff must cover near the far plane";
    const auto pixel = [&](float x, float y) {
        const auto px = static_cast<std::size_t>((1 + x) * 64);
        const auto py = static_cast<std::size_t>((1 - y) * 64);
        return prepass.Unwrap().pixels[py * 128 + px].normal;
    };
    EXPECT_EQ(pixel(-.45F, -.63F), 0U) << "exact far-depth fragment is not covered";
    EXPECT_EQ(pixel(-.45F, .63F), 0U) << "near-clipped geometry is not covered";
    EXPECT_EQ(pixel(-.28F, .12F), 0U) << "transformed UV1 cutout hole";
    EXPECT_EQ(pixel(-.63F, .12F) >> 24, 255U) << "cutoff equality survives on the opaque texel";

    float maxError = 0.0F;
    for (auto [pose, sign] : {std::pair{mirror, 1.0F}, {back, -1.0F}}) {
        const auto model = float4x4::TRS(pose.position, pose.rotation, pose.scale);
        const auto worldN =
            model.TryInverse().Unwrap().Transposed() *
            float4{localNormal.x * sign, localNormal.y * sign, localNormal.z * sign, 0};
        const auto out = camera.viewMatrix * float4{worldN.x, worldN.y, worldN.z, 0};
        const auto expected = math::Normalize(float3{out.x, out.y, out.z});
        const auto packed = pixel(pose.position.x, pose.position.y);
        const auto decoded = render_pipeline_forward::DecodeSceneViewNormal(
            {static_cast<std::uint8_t>(packed), static_cast<std::uint8_t>(packed >> 8),
             static_cast<std::uint8_t>(packed >> 16), static_cast<std::uint8_t>(packed >> 24)});
        ASSERT_TRUE(decoded.has_value());
        maxError = (std::max)(maxError, math::Length(*decoded - expected));
    }
    EXPECT_LE(maxError, .002F);
    world.TryGetComponent<scene::MeshRenderer>(mirrorEntity)->materials[0] = {.assetId = bumped};
    const auto normalMapped = Read({view});
    ASSERT_TRUE(normalMapped.IsOk()) << FormatError(normalMapped.GetError());
    EXPECT_EQ(prepass.Unwrap().pixels, normalMapped.Unwrap().pixels);
    EXPECT_NE(prepass.Unwrap().viewport.pixels, normalMapped.Unwrap().viewport.pixels);
    std::printf("[DEPTH_NORMAL_FAR] covered=%zu coverage_mismatches=%zu depth_mismatches=%zu "
                "mirrored_and_back_l2=%.8g normal_map_invariant=%d\n",
                farCovered, coverageErrors, depthErrors, maxError,
                prepass.Unwrap().pixels == normalMapped.Unwrap().pixels);

    // An atlas can be resident while none of the current draws has a matching baked surface.
    // MASK must agree with the color pass in the lightmapped PSO too, including its extra VS
    // interpolants and the default rectangle selector.
    resource::LightmapResourceDesc atlas{.pageWidth = 4, .pageHeight = 4};
    atlas.surfaces.push_back({.entity = *scene.GetSceneId(mirrorEntity),
                              .mesh = opaqueMesh,
                              .artifact = {0xA210, 11},
                              .uvScaleBias = {1, 1, 0, 0}});
    atlas.planes = resource::LightmapPlaneSource::FromMemory(std::vector<std::byte>(4 * 4 * 16));
    const auto mounted = scene_->resources.RegisterLoaded(
        "/prepass/masked-lightmaps.atlas", resource::LightmapResource(std::move(atlas)));
    ASSERT_TRUE(mounted.IsOk()) << FormatError(mounted.GetError());
    auto lightmaps = std::make_shared<scene::LightmapSet>();
    lightmaps->atlas = mounted.Unwrap();
    ASSERT_TRUE(scene.SetLightmaps(std::move(lightmaps)).IsOk());
    const auto lightmapped = Read({view});
    ASSERT_TRUE(lightmapped.IsOk()) << FormatError(lightmapped.GetError());
    EXPECT_EQ(normalMapped.Unwrap().pixels, lightmapped.Unwrap().pixels);
    EXPECT_EQ(normalMapped.Unwrap().viewport.pixels, lightmapped.Unwrap().viewport.pixels);
    ASSERT_TRUE(scene.SetLightmaps(nullptr).IsOk());

    world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = true; });
    const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
    std::size_t background = 0, wrongBackground = 0;
    for (const auto& value : ao.Unwrap().pixels) {
        if ((value.normal >> 24) != 0U)
            continue;
        ++background;
        wrongBackground += std::bit_cast<float>(value.depth) != 1.0F;
    }
    const auto hole = ao.Unwrap().pixels[56 * 128 + 46];
    EXPECT_EQ(hole.normal, 0U) << "UV-transformed Cutout hole";
    EXPECT_EQ(std::bit_cast<float>(hole.depth), 1.0F);
    EXPECT_GT(background, 100U);
    EXPECT_EQ(wrongBackground, 0U);
    std::printf("[GTAO cutout] background=%zu wrong_clear=%zu\n", background, wrongBackground);
}

TEST_F(ForwardGtao, ContactVisibilityReusesTheFrameSlotWithoutStartingGtaoOrMotion) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0x3800, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa23b, 1}, "/contact/receiver.mesh", MakeQuadMesh(-1.F, 1.F, -1.F, 1.F));
    Surface({0xa23b, 2}, "/contact/blocker.mesh", MakeQuadMesh(-.35F, 0.F, -.55F, .55F),
            {.position = {0, 0, .026F}});
    scene::DirectionalLight* sun = nullptr;
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
        sun = &light;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.95F, 0, .31F}).Unwrap()})
                .IsOk());
    });
    ASSERT_NE(sun, nullptr);
    sun->castsShadow = true;
    auto& ao = Environment();
    const auto extent = render::Extent2D{192, 192};
    auto view = View(Camera(true, extent), extent);
    using Mode = render::IndirectLightingView;
    view.indirectLightingView = Mode::Normal;
    const auto readCombination = [&](bool contact, bool gtao, auto settings, bool abort = false) {
        sun->contactShadowLength = contact ? .45F : 0.F;
        ao.aoEnabled = gtao;
        return Read({settings}, abort,
                    contact ? "SceneAOContact"
                    : gtao  ? "SceneGTAO"
                            : "",
                    0, gtao ? 1 : 0, false, [&](const auto& graph) {
                        auto resource =
                            std::ranges::find(graph.GetResourceDeclarations(), "SceneAOContact",
                                              [](const auto& entry) { return entry.name; });
                        const bool allocated = resource != graph.GetResourceDeclarations().end();
                        EXPECT_EQ(allocated, contact);
                        if (allocated)
                            EXPECT_EQ(resource->desc.format, rhi::Format::R8G8B8A8_UNorm);
                    });
    };
    const auto neither = readCombination(false, false, view);
    ASSERT_TRUE(neither.IsOk()) << FormatError(neither.GetError());
    const auto aoOnly = readCombination(false, true, view);
    ASSERT_TRUE(aoOnly.IsOk()) << FormatError(aoOnly.GetError());
    const auto contact = readCombination(true, false, view);
    ASSERT_TRUE(contact.IsOk()) << FormatError(contact.GetError());
    const auto both = readCombination(true, true, view);
    ASSERT_TRUE(both.IsOk()) << FormatError(both.GetError());
    const auto& contactPixels = contact.Unwrap().pixels;
    const auto& bothPixels = both.Unwrap().pixels;
    ASSERT_EQ(contactPixels.size(), bothPixels.size());
    float darkest = 1.F;
    float difference = 0.F;
    unsigned minRed = 255;
    for (std::size_t i = 0; i < contactPixels.size(); ++i) {
        darkest = (std::min)(darkest, contactPixels[i].green);
        difference = (std::max)(difference, std::abs(contactPixels[i].green - bothPixels[i].green));
        minRed = (std::min)(minRed, Byte(contactPixels[i]));
    }
    EXPECT_EQ(minRed, 255U);
    EXPECT_LE(difference, 1.F / 255.F);
    EXPECT_LT(darkest, 0.75F);
    EXPECT_FLOAT_EQ(contactPixels[20 * extent.width + 150].green, 1.F);
    EXPECT_FLOAT_EQ(contactPixels.front().green, 1.F);
    std::vector<float> planeVisibilityDelta;
    for (unsigned y = 45; y < 85; ++y)
        for (unsigned x = 145; x < 165; ++x)
            planeVisibilityDelta.push_back(1.F - contactPixels[y * extent.width + x].green);
    std::ranges::sort(planeVisibilityDelta);
    EXPECT_LE(planeVisibilityDelta[791], 2.F / 255.F);

    ao.fogEnabled = true;
    ao.fogVolumetric = true;
    ao.fogDensity = 0.02F;
    const auto froxel = readCombination(true, false, view);
    ASSERT_TRUE(froxel.IsOk()) << FormatError(froxel.GetError());
    EXPECT_EQ(froxel.Unwrap().pixels, contactPixels);
    ao.fogEnabled = false;

    auto other = view;
    other.indirectLightingView = Mode::IndirectOff;
    const auto indirectOff = readCombination(true, false, other);
    ASSERT_TRUE(indirectOff.IsOk()) << FormatError(indirectOff.GetError());
    other.extent = {129, 161};
    other.camera = render_runtime::ViewExternalCamera{Camera(false, other.extent)};
    const auto abortedResize = readCombination(true, false, other, true);
    ASSERT_TRUE(abortedResize.IsErr());
    EXPECT_EQ(abortedResize.GetError().Code(), ErrorCode::OperationCancelled);
    const auto resized = readCombination(true, false, other);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    EXPECT_EQ(resized.Unwrap().pixels.size(), other.extent.width * other.extent.height);

    const auto excluded = [&](render_runtime::ViewRequest settings) {
        const auto result = Read({settings}, false, {}, 0, 0, false, [](const auto& graph) {
            EXPECT_EQ(std::ranges::count_if(graph.GetDeclarations(),
                                            [](const auto& pass) {
                                                return pass.name.starts_with("contact_shadows/");
                                            }),
                      0);
        });
        EXPECT_TRUE(result.IsOk()) << FormatError(result.GetError());
    };
    other = view;
    other.indirectLightingView = Mode::AOOnly;
    excluded(other);
    other.indirectLightingView = Mode::IndirectOnly;
    excluded(other);
    other = view;
    other.enableDepthNormalPrepass = false;
    excluded(other);
    other = view;
    other.captureReflectionRadiance = true;
    excluded(other);
    sun->castsShadow = false;
    excluded(view);
}

TEST_F(ForwardGtao, FiveDepthMipsAndTiltedPlanesMatchTheirContracts) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 1}, "/gtao/plane.mesh", MakeQuadMesh(-4.0F, 4.0F, -4.0F, 4.0F));
    constexpr render::Extent2D extent{191, 135};
    constexpr std::uint32_t wp = 192, hp = 144;
    for (bool perspective : {false, true}) {
        SCOPED_TRACE(perspective);
        for (int sign : {-1, 1}) {
            const float yaw = static_cast<float>(sign) * 0.20943951F;
            const float pitch = static_cast<float>(sign) * 0.13962634F;
            auto camera = Camera(perspective, extent, {0, 0, 3},
                                 {std::sin(yaw), std::sin(pitch), 3.0F - std::cos(yaw)});
            if (perspective) {
                camera.projectionMatrix.m[2][0] = 0.08F;
                camera.projectionMatrix.m[2][1] = -0.06F;
            } else {
                camera.projectionMatrix.m[3][0] = 0.08F;
                camera.projectionMatrix.m[3][1] = -0.06F;
            }
            camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
            const auto view = View(camera, extent);
            const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
            ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
            std::array<std::vector<unsigned>, 5> regions;
            for (std::uint32_t y = 0; y < extent.height; ++y) {
                for (std::uint32_t x = 0; x < extent.width; ++x) {
                    const auto p = ao.Unwrap().pixels[y * extent.width + x];
                    if ((p.normal >> 24U) == 0U)
                        continue;
                    const auto band =
                        x < 12 ? 1
                               : (x + 12 >= extent.width
                                      ? 2
                                      : (y < 12 ? 3 : (y + 12 >= extent.height ? 4 : 0)));
                    regions[band].push_back(Byte(p));
                }
            }
            for (std::size_t region = 0; region < regions.size(); ++region) {
                auto& values = regions[region];
                ASSERT_GT(values.size(), 100U);
                std::ranges::sort(values);
                double sum = 0;
                for (auto value : values)
                    sum += value;
                const double mean = sum / (255.0 * static_cast<double>(values.size()));
                const auto p01 = values[values.size() / 100];
                const double good = static_cast<double>(std::ranges::count_if(
                                        values, [](auto value) { return value >= 243U; })) /
                                    static_cast<double>(values.size());
                std::printf(
                    "[GTAO plane] persp=%d sign=%d ROI=%zu mean=%.7f p01=%u/255 good=%.7f\n",
                    perspective, sign, region, mean, p01, good);
                EXPECT_GE(mean, 0.98);
                EXPECT_GE(good, 0.99);
            }
            if (sign < 0)
                continue;
            const auto hardware = Read({view});
            ASSERT_TRUE(hardware.IsOk()) << FormatError(hardware.GetError());
            std::vector<double> reference(wp * hp);
            for (std::uint32_t y = 0; y < hp; ++y)
                for (std::uint32_t x = 0; x < wp; ++x) {
                    const auto d = hardware.Unwrap()
                                       .pixels[(std::min)(y, extent.height - 1) * extent.width +
                                               (std::min)(x, extent.width - 1)]
                                       .depth;
                    reference[y * wp + x] =
                        LinearDepth(std::bit_cast<float>(d), camera.projectionMatrix);
                }
            for (std::uint32_t mip = 0; mip < 5; ++mip) {
                const auto mipImage = Read({view}, false, "WorkingDepth", mip, 1);
                ASSERT_TRUE(mipImage.IsOk()) << FormatError(mipImage.GetError());
                const auto& actual = mipImage.Unwrap().pixels;
                ASSERT_EQ(actual.size(), reference.size());
                double maxError = 0, maxRatio = 0;
                for (std::size_t i = 0; i < reference.size(); ++i) {
                    const auto error =
                        std::abs(std::bit_cast<float>(actual[i].depth) - reference[i]);
                    maxError = (std::max)(maxError, error);
                    maxRatio = (std::max)(maxRatio, error / (std::max)(1e-5, 2e-6 * reference[i]));
                }
                std::printf("[GTAO MIP] persp=%d mip=%u max_error_m=%.9g tolerance_ratio=%.7g\n",
                            perspective, mip, maxError, maxRatio);
                EXPECT_LE(maxRatio, 1.0) << "mip " << mip;
                if (mip == 4)
                    break;
                const auto parentWidth = wp >> mip;
                const auto nextWidth = parentWidth / 2;
                std::vector<double> next(reference.size() / 4);
                for (std::size_t i = 0; i < next.size(); ++i) {
                    const auto top = (i / nextWidth) * 2 * parentWidth + (i % nextWidth) * 2;
                    const std::array values{reference[top], reference[top + 1],
                                            reference[top + parentWidth],
                                            reference[top + parentWidth + 1]};
                    const double max = *std::ranges::max_element(values);
                    double sum = 0, weight = 0;
                    for (const auto z : values) {
                        const auto wi =
                            std::clamp((0.3375 - (max - z)) / (0.615 * 0.3375), 0.0, 1.0);
                        sum += z * wi;
                        weight += wi;
                    }
                    next[i] = sum / weight;
                }
                reference = std::move(next);
            }
        }
    }
}

TEST_F(ForwardGtao, PerpendicularCornersKeepFourWayContactOcclusionAndRecoverAtRadius) {
    using namespace duct;
    ASSERT_TRUE(Prepare(242, true, {0.05F, 0.03F, 0.01F}, 0x4248, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{256, 256};
    const float3 eye{1.2F, 0, 3};
    const float3 right = math::Normalize(float3{3, 0, -1.2F});
    const std::array<float3, 4> ups{float3{0, 1, 0}, right, float3{0, -1, 0}, -right};
    std::array<double, 4> corners{};
    for (std::size_t roll = 0; roll < ups.size(); ++roll) {
        SCOPED_TRACE(roll);
        const auto camera = Camera(false, extent, eye, {}, ups[roll]);
        auto view = View(camera, extent);
        // Hold sampling phase and history fixed while comparing exposure and camera roll.
        view.exposureContext.cameraCut = true;
        const auto result = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        const auto worldFromView = camera.viewMatrix.TryInverse().Unwrap();
        const auto ray = worldFromView * float4{0, 0, -1, 0};
        struct Bin {
            double sum{};
            std::size_t count{};
        };
        std::array<Bin, 11> bins{};
        Bin contact;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const auto p = result.Unwrap().pixels[y * extent.width + x];
                if ((p.normal >> 24U) == 0U)
                    continue;
                const float dx = (static_cast<float>(x) + 0.5F) / 128.0F - 1.0F;
                const float dy = (static_cast<float>(y) + 0.5F) / 128.0F - 1.0F;
                const auto from = worldFromView * float4{dx * 1.2F, -dy * 1.2F, 0, 1};
                const auto point = from + ray * (-from.z / ray.z);
                if (std::abs(point.y) > 0.7F || point.x < 0.05F || point.x >= 0.60F)
                    continue;
                const auto ao = static_cast<double>(Byte(p)) / 255.0;
                auto& bin = bins[static_cast<std::size_t>((point.x - 0.05F) / 0.05F)];
                bin.sum += ao;
                ++bin.count;
                if (point.x <= 0.12F) {
                    contact.sum += ao;
                    ++contact.count;
                }
            }
        }
        ASSERT_GT(contact.count, 50U);
        corners[roll] = contact.sum / static_cast<double>(contact.count);
        EXPECT_LE(corners[roll], 0.85);
        std::printf("[GTAO corner] roll=%zu near=%.6f bins:", roll * 90, corners[roll]);
        double previous = 0;
        for (std::size_t i = 0; i < bins.size(); ++i) {
            ASSERT_GT(bins[i].count, 30U);
            const auto mean = bins[i].sum / static_cast<double>(bins[i].count);
            std::printf(" %.6f", mean);
            EXPECT_GE(mean + 2.0 / 255.0, previous) << i;
            if (i >= 9)
                EXPECT_GE(mean, 0.98) << i;
            previous = mean;
        }
        std::printf("\n");
        if (roll == 0) {
            const auto& data = result.Unwrap();
            unsigned maxDifference = 0;
            for (std::uint32_t y = 0; y < extent.height; ++y)
                for (std::uint32_t x = 0; x < extent.width; ++x) {
                    const auto p = data.pixels[y * extent.width + x];
                    if ((p.normal >> 24U) == 0U)
                        continue;
                    const auto pixel = ReadPixel(data.viewport, x, y);
                    EXPECT_EQ(pixel.r, pixel.g);
                    EXPECT_EQ(pixel.g, pixel.b);
                    const unsigned expected = (std::min)(242U, Byte(p));
                    maxDifference =
                        (std::max)(maxDifference,
                                   static_cast<unsigned>(std::abs(static_cast<int>(pixel.r) -
                                                                  static_cast<int>(expected))));
                }
            EXPECT_LE(maxDifference, 1U);
            const auto baseline = data.viewport.pixels;
            for (const auto ev : {-8.0F, 8.0F}) {
                Environment().compensationEV = ev;
                const auto compensated = Read({view}, false, "SceneGTAO", 0, 1);
                ASSERT_TRUE(compensated.IsOk()) << FormatError(compensated.GetError());
                EXPECT_EQ(compensated.Unwrap().viewport.pixels, baseline);
            }
            Environment().aoEnabled = false;
            const auto disabled = Read({view}, false, {}, 0, 0);
            ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
            EXPECT_NE(disabled.Unwrap().viewport.pixels, baseline);
            Environment().aoEnabled = true;
            Environment().compensationEV = 0;
        }
    }
    const auto [dark, bright] = std::ranges::minmax_element(corners);
    std::printf("[GTAO corner] max_four_way_delta=%.7f\n", *bright - *dark);
    EXPECT_LE(*bright - *dark, 0.04);
}

TEST_F(ForwardGtao, ContactShadowNoiseDoesNotRepeatOrCollapseIntoStripes) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    // The middle of the vertical corner is invariant along Y. Keep the ROI away
    // from the corner's geometry edge and large enough for nine 64x64 screen tiles.
    constexpr render::Extent2D extent{1024, 1024};
    auto camera = Camera(false, extent, {1.2F, 0, 3}, {0.144F, 0, 0});
    camera.projectionMatrix = float4x4::Ortho(-0.42F, 0.42F, -0.42F, 0.42F, 0.1F, 100.0F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    const auto view = View(camera, extent);
    const auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    constexpr int side = 192, origin = 384, lag = 64;
    for (const auto* texture : {"WorkingAOTerm", "SceneGTAO"}) {
        SCOPED_TRACE(texture);
        const auto image = Read({view}, false, texture, 0, 1);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto at = [&](int x, int y) -> Pixel {
            return image.Unwrap().pixels[static_cast<std::size_t>(origin + y) * extent.width +
                                         static_cast<std::size_t>(origin + x)];
        };
        std::vector<std::uint8_t> bytes(side * side);
        std::vector<double> high(side * side);
        double sum = 0, squares = 0, residualSquares = 0;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const auto i = y * side + x;
                const auto pixel = at(x, y);
                ASSERT_EQ(pixel.normal >> 24, 255U);
                bytes[i] = static_cast<std::uint8_t>(Byte(pixel));
                const double v = bytes[i] / 255.0;
                sum += v;
                squares += v * v;
                int weighted = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        weighted += (2 - std::abs(dx)) * (2 - std::abs(dy)) *
                                    static_cast<int>(Byte(at(x + dx, y + dy)));
                high[i] = v - weighted / (16.0 * 255.0);
                residualSquares += high[i] * high[i];
            }
        }
        if (evidence.Unwrap()) {
            const auto saved = tests::rendering::detail::WriteEvidenceBytes(
                *evidence.Unwrap(), std::string(texture) + ".r8", std::as_bytes(std::span{bytes}));
            ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
        }
        const double mean = sum / (side * side);
        const double sigma = std::sqrt((std::max)(0.0, squares / (side * side) - mean * mean));
        EXPECT_LT(mean, 0.99); // A white or uncovered ROI cannot prove spatial uniformity.

        std::array<double, 4> horizontal{}, vertical{};
        for (int y = 0; y + 1 < side; ++y) {
            for (int x = 0; x + 1 < side; ++x) {
                if (x % 32 == 31 || y % 32 == 31)
                    continue; // Compare derivatives only within each 32x32 noise quadrant.
                const auto quadrant = (x / 32 % 2) + 2 * (y / 32 % 2);
                const auto i = y * side + x;
                horizontal[quadrant] += std::abs(high[i + 1] - high[i]);
                vertical[quadrant] += std::abs(high[i + side] - high[i]);
            }
        }
        const auto correlation = [&](int dx, int dy) {
            double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
            const double count = (side - dx) * (side - dy);
            for (int y = 0; y < side - dy; ++y)
                for (int x = 0; x < side - dx; ++x) {
                    const auto u = high[y * side + x];
                    const auto v = high[(y + dy) * side + x + dx];
                    a += u;
                    b += v;
                    aa += u * u;
                    bb += v * v;
                    ab += u * v;
                }
            return (ab - a * b / count) / std::sqrt((aa - a * a / count) * (bb - b * b / count));
        };
        const double corrX = correlation(lag, 0), corrY = correlation(0, lag);
        std::printf("[GTAO uniformity] %s mean=%.6f sigma=%.6f high_rms=%.6f "
                    "lag64_xy=%+.6f,%+.6f vdiff/hdiff=%.6f,%.6f,%.6f,%.6f\n",
                    texture, mean, sigma, std::sqrt(residualSquares / (side * side)), corrX, corrY,
                    vertical[0] / horizontal[0], vertical[1] / horizontal[1],
                    vertical[2] / horizontal[2], vertical[3] / horizontal[3]);
        for (std::size_t q = 0; q < horizontal.size(); ++q) {
            EXPECT_GT(horizontal[q], 0.0) << q;
            EXPECT_GE(vertical[q], 0.45 * horizontal[q]) << q;
            EXPECT_LE(vertical[q], 2.2 * horizontal[q]) << q;
        }
        EXPECT_LT(std::abs(corrX), 0.15);
        EXPECT_LT(std::abs(corrY), 0.15);
    }
}

TEST_F(ForwardGtao, ThinSilhouetteDoesNotDarkenTheSeparatedWallOrBackground) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 4}, "/gtao/background.mesh", MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
    const auto front = Surface({0xa22b, 5}, "/gtao/thin-front.mesh",
                               MakeQuadMesh(-0.04F, 0.04F, -0.55F, 0.55F), {.position = {0, 0, 1}});
    const auto back =
        Surface({0xa22b, 6}, "/gtao/thin-back.mesh", MakeQuadMesh(-0.04F, 0.04F, -0.55F, 0.55F),
                {.position = {0, 0, 0.999F}});
    constexpr render::Extent2D extent{191, 165};
    auto view = View(Camera(false, extent), extent);
    const auto withSlab = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(withSlab.IsOk()) << FormatError(withSlab.GetError());
    auto withDepth = Read({view});
    ASSERT_TRUE(withDepth.IsOk()) << FormatError(withDepth.GetError());
    scene_->world.TryGetComponent<scene::MeshRenderer>(front)->visible = false;
    scene_->world.TryGetComponent<scene::MeshRenderer>(back)->visible = false;
    const auto withoutSlab = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(withoutSlab.IsOk()) << FormatError(withoutSlab.GetError());
    unsigned maxDarkening = 0;
    std::size_t slab = 0, wall = 0, background = 0, wrongClear = 0;
    for (std::size_t i = 0; i < withSlab.Unwrap().pixels.size(); ++i) {
        const auto pixel = withSlab.Unwrap().pixels[i];
        if ((pixel.normal >> 24U) == 0U) {
            ++background;
            wrongClear += Byte(pixel) != 255U;
        } else if (std::bit_cast<float>(withDepth.Unwrap().pixels[i].depth) > 0.024F) {
            ++wall;
            const auto clean = Byte(withoutSlab.Unwrap().pixels[i]);
            maxDarkening = (std::max)(maxDarkening, clean - (std::min)(clean, Byte(pixel)));
        } else {
            ++slab;
        }
    }
    std::printf(
        "[GTAO thin] max_darkening=%u/255 wall=%zu slab=%zu background=%zu wrong_clear=%zu\n",
        maxDarkening, wall, slab, background, wrongClear);
    EXPECT_GT(slab, 100U);
    EXPECT_GT(wall, 1000U);
    EXPECT_GT(background, 100U);
    EXPECT_EQ(wrongClear, 0U);
    EXPECT_LE(maxDarkening, 2U);
}

TEST_F(ForwardGtao, LinearSceneColorAppliesOcclusionToIndirectLightOnly) {
    using namespace duct;
    constexpr std::array albedo{0.8F, 0.2F, 0.05F};
    constexpr std::array emissive{0.05F, 0.03F, 0.01F};
    constexpr float roughness = 0.6F;
    ASSERT_TRUE(Prepare(242, true, {emissive[0], emissive[1], emissive[2]}, 0x3c00, true,
                        {albedo[0], albedo[1], albedo[2]}, roughness, true)
                    .IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{256, 256};
    const float3 eye{1.2F, 0, 3};
    const auto camera = Camera(false, extent, eye);
    auto view = View(camera, extent);
    // The analytic response and pixel readback must use the same AO sample.
    view.exposureContext.cameraCut = true;
    const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOnly;
    const auto indirect = Read({view}, false, "SceneColor", 0, 1);
    ASSERT_TRUE(indirect.IsOk()) << FormatError(indirect.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOff;
    const auto direct = Read({view}, false, "SceneColor", 0, 1);
    ASSERT_TRUE(direct.IsOk()) << FormatError(direct.GetError());
    Environment().aoEnabled = false;
    const auto directOff = Read({view}, false, "SceneColor", 0, 0);
    ASSERT_TRUE(directOff.IsOk()) << FormatError(directOff.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOnly;
    const auto indirectOff = Read({view}, false, "SceneColor", 0, 0);
    ASSERT_TRUE(indirectOff.IsOk()) << FormatError(indirectOff.GetError());

    const auto worldFromView = camera.viewMatrix.TryInverse().Unwrap();
    const auto ray = worldFromView * float4{0, 0, -1, 0};
    constexpr double materialAo = 242.0 / 255.0;
    std::size_t contacts = 0;
    double maxIndirectError = 0, maxBaselineError = 0, maxDirectError = 0;
    float maxDirectAboveEmissive = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto i = y * extent.width + x;
            const auto sample = ao.Unwrap().pixels[i];
            if ((sample.normal >> 24) == 0U || Byte(sample) > 216U)
                continue;
            const float dx = (static_cast<float>(x) + 0.5F) / 128.0F - 1.0F;
            const float dy = (static_cast<float>(y) + 0.5F) / 128.0F - 1.0F;
            const auto from = worldFromView * float4{dx * 1.2F, -dy * 1.2F, 0, 1};
            const auto p = from + ray * (-from.z / ray.z);
            if (p.x < 0.05F || p.x > 0.12F || std::abs(p.y) > 0.7F)
                continue; // Only the +Z receiver, not the wall.
            ++contacts;
            const double v = Byte(sample) / 255.0;
            const double ndv = math::Normalize(eye - float3{p.x, p.y, p.z}).z;
            const double f = 0.04 + (1.0 - roughness - 0.04) * std::pow(1.0 - ndv, 5.0);
            // Unit prefilter radiance and LUT (0, 1) make the specular term exactly 1.
            const double specAo = std::clamp(
                std::pow(ndv + v, std::exp2(-16.0 * roughness * roughness - 1)) - 1.0 + v, 0.0,
                1.0);
            const auto color = indirect.Unwrap().pixels[i].Color();
            const auto noAo = indirectOff.Unwrap().pixels[i].Color();
            const auto directColor = direct.Unwrap().pixels[i].Color();
            const auto directOffColor = directOff.Unwrap().pixels[i].Color();
            for (std::size_t c = 0; c < albedo.size(); ++c) {
                const double rho = albedo[c];
                const double diffuse = (1.0 - f) * rho / 3.14159265358979323846;
                const double bounce = std::clamp(
                    (std::max)(v, v * (0.6903 + 2.7552 * rho +
                                       v * (0.6417 - 4.7951 * rho + v * (2.0404 * rho - 0.3324)))),
                    0.0, 1.0);
                maxIndirectError =
                    (std::max)(maxIndirectError,
                               std::abs(color[c] - (diffuse * bounce + specAo + emissive[c])));
                maxBaselineError =
                    (std::max)(maxBaselineError,
                               std::abs(noAo[c] - ((diffuse + 1.0) * materialAo + emissive[c])));
                maxDirectError =
                    (std::max)(maxDirectError,
                               std::abs(static_cast<double>(directColor[c]) - directOffColor[c]));
                maxDirectAboveEmissive =
                    (std::max)(maxDirectAboveEmissive, directColor[c] - emissive[c]);
            }
        }
    }
    EXPECT_GT(contacts, 100U);
    EXPECT_GT(maxDirectAboveEmissive, 0.05F);
    EXPECT_LE(maxIndirectError, 0.001);
    EXPECT_LE(maxBaselineError, 0.001);
    EXPECT_EQ(maxDirectError, 0.0);
    std::printf("[GTAO HDR] samples=%zu indirect_error=%.9g baseline_error=%.9g "
                "direct_emissive_delta=%.9g\n",
                contacts, maxIndirectError, maxBaselineError, maxDirectError);
}

TEST_F(ForwardGtao, FrameSlotsSurviveResizesAbortsAndViewModeChanges) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    auto view = View(Camera(false, {1920, 1080}), {1920, 1080});
    for (const auto extent : {render::Extent2D{1920, 1080}, {1919, 1079}, {1, 1}}) {
        view.extent = extent;
        const auto full = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(full.IsOk()) << FormatError(full.GetError());
        const auto mismatches =
            std::ranges::count_if(full.Unwrap().pixels, [](Pixel p) { return Byte(p) != 255U; });
        std::printf("[GTAO extent] %ux%u background mismatches=%lld\n", extent.width, extent.height,
                    static_cast<long long>(mismatches));
        EXPECT_EQ(mismatches, 0);
    }
    view.extent = {113, 97};
    auto second = view;
    second.outputId = {"gtao.second"};
    second.extent = {67, 55};
    second.enableDepthNormalPrepass = false;
    const auto baseline = Read({view, second}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    const auto aborted = Read({view, second}, true, "SceneGTAO", 0, 1);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    const auto recovered = Read({view, second}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(recovered.Unwrap().pixels, baseline.Unwrap().pixels);
    Environment().aoIntensity = 0;
    const auto zero = Read({view}, false, {}, 0, 0);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    Environment().aoIntensity = 1;
    for (int mode = 0; mode < 3; ++mode) {
        auto isolated = view;
        if (mode == 0)
            isolated.shading = render_runtime::ViewWireframeShading{};
        if (mode == 1)
            isolated.captureReflectionRadiance = true;
        if (mode == 2)
            isolated.enableDepthNormalPrepass = false; // Material preview / thumbnail request.
        const auto skipped = Read({isolated}, false, {}, 0, 0);
        ASSERT_TRUE(skipped.IsOk()) << FormatError(skipped.GetError());
    }
    auto invalid = Camera(false, view.extent);
    invalid.projectionMatrix.m[0][1] = 0.1F;
    invalid.viewProjectionMatrix = invalid.projectionMatrix * invalid.viewMatrix;
    view.camera = render_runtime::ViewExternalCamera{invalid};
    const auto bad = Read({view});
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(bad.GetError().Message().find(view.outputId.value), std::string_view::npos);
    std::printf("[GTAO isolation] excluded modes: 0 compute passes, 0 AO textures per view\n");
}

} // namespace duct::tests::rendering::forward_fixture
