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
#include "engine/rendering/postprocess/bloom_pass.h"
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

class ForwardAutoExposure : public ForwardIndirectLighting {
  protected:
    struct MeteredFrame {
        std::vector<std::array<std::uint32_t, 1027>> words;
        ViewportReadback display;
        std::size_t reductions = 0;
        auto EV(std::size_t view = 0) const -> float {
            return std::bit_cast<float>(words[view][1024]);
        }
        auto Exposure(std::size_t view = 0) const -> float {
            return std::bit_cast<float>(words[view][1025]);
        }
    };

    void SetUp() override {
        ForwardIndirectLighting::SetUp();
        if (HasFatalFailure() || IsSkipped())
            return;
        ASSERT_TRUE(Prepare(255, false, {}, 0).IsOk());
        scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
            [&](duct::ecs::EntityHandle, auto& value) { exposure_ = &value; });
        ASSERT_NE(exposure_, nullptr);
        exposure_->exposureMode = duct::scene::ExposureMode::Auto;
        scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
            [](duct::ecs::EntityHandle, auto& mesh) { mesh.visible = false; });
    }

    auto SetGray(float value, duct::scene::EnvironmentComponent& environment)
        -> duct::Result<void> {
        using namespace duct;
        resource::EnvironmentResourceDesc desc;
        desc.envCubemapSize = desc.irradianceSize = desc.prefilterSize = 1;
        desc.envCubemapMipLevels = desc.prefilterMipLevels = 1;
        const auto gray = math::FloatToHalfBits(value);
        for (int face = 0; face < 6; ++face) {
            for (const std::uint16_t word : {gray, gray, gray, std::uint16_t{0x3c00}}) {
                desc.envCubemapPixels.push_back(static_cast<std::byte>(word));
                desc.envCubemapPixels.push_back(static_cast<std::byte>(word >> 8));
            }
        }
        desc.prefilterPixels.resize(48);
        desc.irradiancePixels.resize(48);
        DUCT_TRY_ASSIGN(auto cpu, resource::CreateEnvironmentResource(std::move(desc)));
        const AssetId id{0xe005, ++environmentCount_};
        const auto path = "/auto_exposure/gray_" + std::to_string(environmentCount_);
        DUCT_TRY(scene_->assets.RegisterAsset(
            id, path, resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto registered,
                        scene_->resources.RegisterLoaded(path, std::move(cpu)));
        environment.environment = {.assetId = id};
        return Result<void>::Ok();
    }

    auto View(duct::render::Extent2D extent = {128, 128}) -> duct::render_runtime::ViewRequest {
        return {.outputId = {"exposure.main"},
                .camera =
                    duct::render_runtime::ViewExternalCamera{MakeExternalCameraView().Unwrap()},
                .extent = extent,
                .enableDepthNormalPrepass = true};
    }

    auto Meter(std::vector<duct::render_runtime::ViewRequest> views, float dt = 0.0F,
               bool abort = false,
               const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& raw = {},
               std::string_view firstMeteredOutput = {}) -> duct::Result<MeteredFrame> {
        using namespace duct;
        auto& context = setup_->context;
        auto& device = *context.device;
        auto& runtime = *scene_->runtime;
        std::vector<render::OutputId> outputs;
        for (const auto& view : views)
            outputs.push_back(view.outputId);
        if (!firstMeteredOutput.empty())
            outputs.front().value = firstMeteredOutput;
        const auto totalBytes = postprocess::kExposureBufferBytes * outputs.size();
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = totalBytes,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                             .debugName = "auto_exposure_readback"}));
        MeteredFrame result;
        result.words.resize(outputs.size());
        std::vector<bool> copied(outputs.size());
        const auto read = [&](frame_graph::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            if (raw)
                DUCT_TRY(raw(graph));
            for (const auto& pass : builder.GetDeclarations())
                result.reductions += pass.name.starts_with("exposure_reduce/");
            if (abort)
                return Result<void>::Err(ErrorCode::OperationCancelled, "Discard exposure frame",
                                         ErrorSubsystem::Rendering);
            const auto destination = builder.ImportBuffer(
                "exposure readback", staging,
                {.sizeBytes = totalBytes,
                 .usage = rhi::BufferUsage::TransferDst,
                 .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                 .initialState = rhi::ResourceState::CopyDst,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
            for (std::size_t i = 0; i < outputs.size(); ++i) {
                const auto& declarations = builder.GetResourceDeclarations();
                const auto record =
                    std::ranges::find(declarations, "exposure/" + outputs[i].value,
                                      &frame_graph::Builder::ResourceDeclaration::name);
                if (record == declarations.end())
                    continue;
                copied[i] = true;
                const auto source = record->handle;
                DUCT_TRY(builder.BeginPass(
                    "read exposure/" + outputs[i].value, frame_graph::PassType::Copy,
                    [source, destination, i](frame_graph::ExecuteContext& execute) -> Result<void> {
                        DUCT_TRY_ASSIGN(
                            auto buffer,
                            execute.ResolveBuffer(source, frame_graph::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto readback,
                                        execute.ResolveBuffer(
                                            destination, frame_graph::FrameAccessIntent::Write));
                        return execute.commandList.CopyBufferRegion(
                            buffer, 0, readback, i * postprocess::kExposureBufferBytes,
                            postprocess::kExposureBufferBytes);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                      frame_graph::FrameAccessStage::Transfer,
                                      frame_graph::FrameQueueIntent::Graphics));
                DUCT_TRY(builder.Write(destination, rhi::ResourceState::CopyDst,
                                       frame_graph::FrameAccessStage::Transfer,
                                       frame_graph::FrameQueueIntent::Graphics));
            }
            return Result<void>::Ok();
        };
        auto frame =
            RenderAndReadViewport(*context.platform, device, context.primaryPresentationTarget,
                                  runtime, *scene_->lifecycle, MakeExternalCameraView().Unwrap(),
                                  {}, std::move(views), nullptr, {}, nullptr, {}, read, dt);
        auto captured = [&]() -> Result<MeteredFrame> {
            DUCT_TRY_ASSIGN(result.display, std::move(frame));
            for (std::size_t i = 0; i < outputs.size(); ++i) {
                if (copied[i])
                    DUCT_TRY(device.ReadBuffer(staging, i * postprocess::kExposureBufferBytes,
                                               std::as_writable_bytes(std::span{result.words[i]})));
            }
            return Result<MeteredFrame>::Ok(std::move(result));
        }();
        device.DestroyBuffer(staging);
        return captured;
    }

    auto Raw(std::span<const std::uint16_t> pixels, duct::render::Extent2D extent,
             std::span<const std::uint32_t> seed = {}, std::uint32_t low = 500,
             std::uint32_t high = 9000) -> duct::Result<MeteredFrame> {
        using namespace duct;
        auto& gpu = *setup_->context.gpuRuntime;
        auto& device = gpu.GetDevice();
        postprocess::ExposurePasses passes;
        rhi::TextureHandle source{};
        rhi::BufferHandle buffer{};
        rhi::BindGroupHandle storage{}, histogram{};
        constexpr auto usage = postprocess::kExposureBufferUsage | rhi::BufferUsage::TransferDst;
        constexpr auto textureUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
        auto result = [&]() -> Result<MeteredFrame> {
            DUCT_TRY_ASSIGN(auto shaders,
                            shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
            DUCT_TRY(passes.Prepare(gpu, shaders));
            DUCT_TRY_ASSIGN(buffer, gpu.CreateBuffer({.size = postprocess::kExposureBufferBytes,
                                                      .usage = usage}));
            DUCT_TRY_ASSIGN(storage, passes.Allocate(gpu, false));
            DUCT_TRY(passes.Bind(gpu, storage, buffer));
            if (seed.empty()) {
                DUCT_TRY_ASSIGN(source,
                                gpu.CreateTexture({.width = extent.width,
                                                   .height = extent.height,
                                                   .format = rhi::Format::R16G16B16A16_SFloat,
                                                   .usage = textureUsage}));
                DUCT_TRY_ASSIGN(auto uploaded,
                                gpu.UploadTexture2D({.dst = source,
                                                     .width = extent.width,
                                                     .height = extent.height,
                                                     .format = rhi::Format::R16G16B16A16_SFloat,
                                                     .data = std::as_bytes(pixels)}));
                DUCT_TRY(gpu.ConsumeUpload(uploaded));
                DUCT_TRY_ASSIGN(histogram, passes.Allocate(gpu, true));
                DUCT_TRY(passes.Bind(gpu, histogram, buffer, source));
            } else {
                DUCT_TRY_ASSIGN(auto uploaded,
                                gpu.UploadBuffer({.dst = buffer, .data = std::as_bytes(seed)}));
                DUCT_TRY(gpu.ConsumeUpload(uploaded));
            }
            exposure_->exposureMode = scene::ExposureMode::Manual;
            return Meter({View()}, 0.0F, false, [&](frame_graph::Graph& rawGraph) -> Result<void> {
                auto& builder = rawGraph.GetBuilder();
                const auto history = builder.ImportBuffer(
                    "exposure/exposure.main", buffer,
                    {.sizeBytes = postprocess::kExposureBufferBytes,
                     .usage = usage,
                     .initialState = rhi::ResourceState::Common,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
                const postprocess::ExposureReduction params{-16, 24, 0, 0, 3, 1, low, high};
                if (!seed.empty())
                    return passes.AppendReduce(builder, "raw", history, storage, params);
                const auto image = builder.ImportTexture(
                    "meter input", source,
                    {.width = extent.width,
                     .height = extent.height,
                     .usage = textureUsage,
                     .format = rhi::Format::R16G16B16A16_SFloat,
                     .initialState = rhi::ResourceState::ShaderRead,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                     .outputKind = frame_graph::FrameOutputKind::Offscreen,
                     .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
                return passes.Append(builder, "raw", image, history, extent, storage, histogram,
                                     false, true, params);
            });
        }();
        DUCT_TRY_ASSIGN(auto token, device.IssueCompletedRetirementToken(
                                        rhi::GpuQueueClass::Graphics, "exposure raw fixture"));
        for (auto group : {histogram, storage})
            if (group.IsValid())
                DUCT_TRY(gpu.RetireBindGroup(group, token));
        if (source.IsValid())
            DUCT_TRY(gpu.RetireTexture(source, token));
        if (buffer.IsValid())
            DUCT_TRY(gpu.RetireBuffer(buffer, token));
        DUCT_TRY(passes.Destroy(gpu, token));
        gpu.CollectRetired();
        return result;
    }

    duct::scene::EnvironmentComponent* exposure_ = nullptr;
    std::uint64_t environmentCount_ = 0;
};

// Read the two actual Tonemap inputs without changing texture usage or bypassing production Bloom.
class BloomTonemapInputs {
  public:
    using Pixel = std::array<std::uint32_t, 4>;

    struct Image {
        duct::render::Extent2D extent;
        duct::rhi::BindGroupHandle bindings;
        duct::rhi::BufferHandle staging;
        std::vector<Pixel> pixels;

        [[nodiscard]] auto At(int x, int y, unsigned component) const -> float {
            x = std::clamp(x, 0, int(extent.width) - 1);
            y = std::clamp(y, 0, int(extent.height) - 1);
            return std::bit_cast<float>(pixels[y * extent.width + x][component]);
        }
    };

    explicit BloomTonemapInputs(duct::rhi::Device& device) : device_(device) {}
    BloomTonemapInputs(const BloomTonemapInputs&) = delete;
    auto operator=(const BloomTonemapInputs&) -> BloomTonemapInputs& = delete;
    ~BloomTonemapInputs() {
        for (const auto* image : {&scene, &bloom}) {
            if (image->bindings.IsValid())
                device_.FreeBindGroup(image->bindings);
            if (image->staging.IsValid())
                device_.DestroyBuffer(image->staging);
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

    auto Append(duct::frame_graph::Builder& graph, const duct::render::OutputId& output,
                const duct::shader::Library& library, duct::render::Extent2D extent,
                const duct::scene::EnvironmentComponent& environment) -> duct::Result<void> {
        using namespace duct;
        const auto& declarations = graph.GetDeclarations();
        const auto tonemap = std::ranges::find(declarations, "tonemap/" + output.value,
                                               &frame_graph::Builder::PassDeclaration::name);
        if (tonemap == declarations.end())
            return Result<void>::Err(ErrorCode::InvalidState, "Missing viewport Tonemap",
                                     ErrorSubsystem::Rendering);
        const postprocess::BloomSettings settings{.enabled = environment.bloomEnabled,
                                                  .intensity = environment.bloomIntensity,
                                                  .threshold = environment.bloomThreshold,
                                                  .softKnee = environment.bloomSoftKnee,
                                                  .filterRadius = environment.bloomFilterRadius};
        DUCT_TRY_ASSIGN(const auto pyramid, postprocess::PlanBloomPyramid(extent, settings));
        if (pyramid.count <= 1)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Expected a reconstructed Bloom pyramid",
                                     ErrorSubsystem::Rendering);
        scale = settings.intensity / float(pyramid.count);
        exposure =
            scene::ComputeExposureMultiplier(environment.manualEV, environment.compensationEV);
        scene.extent = extent;
        bloom.extent = pyramid.extents.front();

        auto hdrInput = frame_graph::kInvalidResourceHandle;
        auto bloomInput = frame_graph::kInvalidResourceHandle;
        for (const auto& use : tonemap->uses) {
            const auto* declaration = graph.FindResourceDeclarationFor(use.resource);
            if (use.state != rhi::ResourceState::ShaderRead || !declaration ||
                declaration->desc.format != rhi::Format::R16G16B16A16_SFloat)
                continue;
            const auto& desc = declaration->desc;
            if (desc.width == extent.width && desc.height == extent.height)
                hdrInput = use.resource;
            if (declaration->name == "BloomUp" && desc.width == bloom.extent.width &&
                desc.height == bloom.extent.height)
                bloomInput = use.resource;
        }
        if (hdrInput == frame_graph::kInvalidResourceHandle ||
            bloomInput == frame_graph::kInvalidResourceHandle)
            return Result<void>::Err(ErrorCode::InvalidState, "Missing RGBA16F Tonemap inputs",
                                     ErrorSubsystem::Rendering);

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
        DUCT_TRY_ASSIGN(layout_, device_.CreatePipelineLayout(
                                     {.bindGroupLayouts = std::span{&bindingLayout_, 1},
                                      .pushConstantRanges = std::span{&range, 1}}));
        DUCT_TRY_ASSIGN(pipeline_, device_.CreateComputePipeline(
                                       {.computeShader = shader_, .pipelineLayout = layout_}));
        DUCT_TRY_ASSIGN(sampler_,
                        device_.CreateSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                               .addressV = rhi::AddressMode::ClampToEdge}));
        DUCT_TRY(AppendRead(graph, hdrInput, scene, "test SceneColor"));
        return AppendRead(graph, bloomInput, bloom, "test BloomOutput");
    }

    auto Read() -> duct::Result<void> {
        for (auto* image : {&scene, &bloom}) {
            image->pixels.resize(image->extent.width * image->extent.height);
            DUCT_TRY(device_.ReadBuffer(image->staging, 0,
                                        std::as_writable_bytes(std::span{image->pixels})));
            const auto finite = [](const Pixel& pixel) {
                return std::isfinite(std::bit_cast<float>(pixel[0])) &&
                       std::isfinite(std::bit_cast<float>(pixel[2])) &&
                       std::isfinite(std::bit_cast<float>(pixel[3]));
            };
            const auto bad = std::ranges::find_if_not(image->pixels, finite);
            if (bad != image->pixels.end()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    std::string(image == &scene ? "SceneColor" : "BloomOutput") +
                        " has non-finite HDR data at texel " +
                        std::to_string(bad - image->pixels.begin()),
                    duct::ErrorSubsystem::Rendering);
            }
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto UnditheredCode(int x, int y, unsigned component) const -> int {
        const float u =
            (float(x) + 0.5F) * (float(bloom.extent.width) / float(scene.extent.width)) - 0.5F;
        const float v =
            (float(y) + 0.5F) * (float(bloom.extent.height) / float(scene.extent.height)) - 0.5F;
        const int bx = int(std::floor(u)), by = int(std::floor(v));
        const float top =
            std::lerp(bloom.At(bx, by, component), bloom.At(bx + 1, by, component), u - bx);
        const float bottom =
            std::lerp(bloom.At(bx, by + 1, component), bloom.At(bx + 1, by + 1, component), u - bx);
        const float linear = scene.At(x, y, component);
        const float hdr = std::clamp(linear * exposure, 0.0F, 65000.0F) +
                          (std::max)(std::lerp(top, bottom, v - by), 0.0F) * scale;
        const float aces = std::clamp(
            hdr * (2.51F * hdr + 0.03F) / (hdr * (2.43F * hdr + 0.59F) + 0.14F), 0.0F, 1.0F);
        const float srgb =
            aces <= 0.0031308F ? 12.92F * aces : 1.055F * std::pow(aces, 1.0F / 2.4F) - 0.055F;
        return int(std::lround(255.0F * srgb));
    }

  private:
    auto AppendRead(duct::frame_graph::Builder& builder, duct::frame_graph::ResourceHandle source,
                    Image& image, const char* label) -> duct::Result<void> {
        using namespace duct;
        namespace fg = frame_graph;
        const auto [width, height] = image.extent;
        const auto bytes = std::uint64_t{width} * height * sizeof(Pixel);
        DUCT_TRY_ASSIGN(image.bindings, device_.AllocateBindGroup(bindingLayout_));
        DUCT_TRY_ASSIGN(image.staging,
                        device_.CreateBuffer({.size = bytes,
                                              .usage = rhi::BufferUsage::TransferDst,
                                              .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
        DUCT_TRY_ASSIGN(const auto unpacked,
                        builder.CreateBuffer(
                            {.sizeBytes = bytes,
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
                DUCT_TRY_ASSIGN(auto texture,
                                ctx.ResolveTexture(source, fg::FrameAccessIntent::Read));
                DUCT_TRY_ASSIGN(auto buffer,
                                ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Write));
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
                               fg::FrameAccessStage::ComputeShader,
                               fg::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.BeginPass(
            std::string("Copy ") + label, fg::PassType::Copy,
            [unpacked, readback, bytes](fg::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto from,
                                ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Read));
                DUCT_TRY_ASSIGN(auto to, ctx.ResolveBuffer(readback, fg::FrameAccessIntent::Write));
                return ctx.commandList.CopyBufferRegion(from, 0, to, 0, bytes);
            },
            {.hasSideEffects = true}));
        DUCT_TRY(builder.Read(unpacked, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                              fg::FrameQueueIntent::Graphics));
        return builder.Write(readback, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             fg::FrameQueueIntent::Graphics);
    }

    duct::rhi::Device& device_;
    Image scene, bloom;
    float exposure = 1.0F, scale = 0.0F;
    duct::rhi::ShaderHandle shader_;
    duct::rhi::SamplerHandle sampler_;
    duct::rhi::BindGroupLayoutHandle bindingLayout_;
    duct::rhi::PipelineHandle layout_;
    duct::rhi::PipelineHandle pipeline_;
};

class ForwardBloom : public ForwardAutoExposure {
  protected:
    void SetUp() override {
        ForwardAutoExposure::SetUp();
        if (HasFatalFailure() || IsSkipped())
            return;
        ASSERT_TRUE(setup_->context.adapter.has_value());
        ASSERT_NE(setup_->context.adapter->type, duct::rhi::AdapterType::Software);
        std::printf("[Bloom adapter] %s\n", setup_->context.adapter->name.c_str());
        exposure_->exposureMode = duct::scene::ExposureMode::Manual;
        exposure_->aoEnabled = false;
    }

    // Place texel centers at pixel centers through the fixture's [-1, 1] orthographic view.
    // Nearest filtering keeps a pulse or a non-finite texel local until Bloom consumes SceneColor.
    auto SetPattern(duct::render::Extent2D extent, std::span<const std::uint16_t> pixels)
        -> duct::Result<void> {
        using namespace duct;
        constexpr AssetId meshId{0xb100, 1};
        if (pattern_.IsNull()) {
            RegisterMesh(scene_->resources, scene_->assets, meshId, "/bloom/pattern.mesh",
                         MakeQuadMesh(-1, 1, -1, 1));
            DUCT_TRY_ASSIGN(pattern_, scene_->scene.CreateEntity());
            DUCT_TRY_ASSIGN(auto renderer,
                            scene_->world.AddComponent<scene::MeshRenderer>(pattern_));
            renderer.get().meshRef.assetId = meshId;
            renderer.get().materials.resize(1);
        }
        const auto generation = ++patternGeneration_;
        const auto name = "/bloom/pattern" + std::to_string(generation);
        const AssetId textureId{0xb101, generation}, materialId{0xb102, generation};
        const auto bytes = std::as_bytes(pixels);
        DUCT_TRY_ASSIGN([[maybe_unused]] auto texture,
                        scene_->resources.RegisterLoaded(
                            name + ".texture",
                            resource::TextureResource(extent.width, extent.height,
                                                      resource::TextureFormat::R16G16B16A16_SFloat,
                                                      {bytes.begin(), bytes.end()}, 1)));
        DUCT_TRY(scene_->assets.RegisterAsset(
            textureId, name + ".texture",
            resource::Traits<resource::TextureResource>::GetTypeHash()));
        resource::MaterialTextureSlots slots;
        slots.emissiveMap.texture.assetId = textureId;
        slots.emissiveMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
        slots.emissiveMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto material,
            scene_->resources.RegisterLoaded(
                name + ".material", MaterialResource({0, 0, 0, 1}, 0, 1, 0, {1, 1, 1}, slots)));
        DUCT_TRY(scene_->assets.RegisterAsset(materialId, name + ".material",
                                              resource::Traits<MaterialResource>::GetTypeHash()));
        scene_->world.TryGetComponent<scene::MeshRenderer>(pattern_)->materials.front().assetId =
            materialId;
        return Result<void>::Ok();
    }

    using PyramidHandles = std::vector<duct::rhi::TextureHandle>;
    using InspectPyramids = std::function<void(duct::rhi::FrameResourceContext, PyramidHandles)>;

    auto Draw(std::vector<duct::render_runtime::ViewRequest> views, std::size_t bloomPasses,
              duct::app::GpuFrameTimer* timer = nullptr, const InspectPyramids& inspect = {},
              BloomTonemapInputs* tonemapInputs = nullptr) -> duct::Result<ViewportReadback> {
        using namespace duct;
        auto& context = setup_->context;
        std::vector<frame_graph::ResourceHandle> pyramids;
        const auto extent = views.front().extent;
        const auto outputId = views.front().outputId;
        auto viewport = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, MakeExternalCameraView().Unwrap(), {}, std::move(views), nullptr,
            {}, nullptr, {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                auto& builder = graph.GetBuilder();
                const auto passes =
                    std::ranges::count_if(builder.GetDeclarations(), [](const auto& pass) {
                        return pass.name.starts_with("bloom_");
                    });
                EXPECT_EQ(passes, bloomPasses);
                const auto resources = std::ranges::count_if(
                    builder.GetResourceDeclarations(), [](const auto& resource) {
                        return resource.name == "BloomDown" || resource.name == "BloomUp";
                    });
                EXPECT_EQ(resources, bloomPasses);
                if (inspect) {
                    for (const auto& resource : builder.GetResourceDeclarations())
                        if (resource.name == "BloomDown" || resource.name == "BloomUp")
                            pyramids.push_back(resource.handle);
                }
                if (tonemapInputs)
                    return tonemapInputs->Append(builder, outputId, *scene_->shaderLibrary, extent,
                                                 *exposure_);
                return Result<void>::Ok();
            },
            1.0F / 60.0F, timer,
            [&](const frame_graph::Physicalization& physical, rhi::FrameResourceContext frame) {
                if (!inspect)
                    return;
                PyramidHandles handles;
                for (const auto id : pyramids) {
                    const auto handle = physical.textureHandles.find(id);
                    ASSERT_NE(handle, physical.textureHandles.end());
                    handles.push_back(handle->second);
                }
                inspect(frame, std::move(handles));
            });
        if (viewport.IsOk() && tonemapInputs) {
            DUCT_TRY(tonemapInputs->Read());
        }
        return viewport;
    }

    static auto PatternPixels(duct::render::Extent2D extent, float gray)
        -> std::vector<std::uint16_t> {
        auto pixels = std::vector<std::uint16_t>(extent.width * extent.height * 4,
                                                 duct::math::FloatToHalfBits(gray));
        for (std::size_t index = 3; index < pixels.size(); index += 4)
            pixels[index] = 0x3c00;
        return pixels;
    }

    duct::ecs::EntityHandle pattern_{};
    std::uint64_t patternGeneration_ = 0;
};

TEST_F(ForwardBloom, DisabledAndDebugOrCaptureViewsDeclareNoBloomResources) {
    using namespace duct;
    ASSERT_TRUE(SetGray(1.2F, *exposure_).IsOk());
    auto view = View();
    const auto baseline = Draw({view}, 0);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 0;
    const auto zero = Draw({view}, 0);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    EXPECT_EQ(zero.Unwrap().pixels, baseline.Unwrap().pixels);

    exposure_->bloomIntensity = 1.0F;
    for (const auto mode :
         {render::IndirectLightingView::IndirectOff, render::IndirectLightingView::IndirectOnly,
          render::IndirectLightingView::AOOnly}) {
        view.indirectLightingView = mode;
        const auto draw = Draw({view}, 0);
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
    }
    view = View();
    view.shading = render_runtime::ViewWireframeShading{};
    const auto wire = Draw({view}, 0);
    ASSERT_TRUE(wire.IsOk()) << FormatError(wire.GetError());
    view = View();
    view.captureReflectionRadiance = true;
    const auto reflection = Draw({view}, 0);
    ASSERT_TRUE(reflection.IsOk()) << FormatError(reflection.GetError());
    view = View({1, 64});
    const auto tiny = Draw({view}, 0);
    ASSERT_TRUE(tiny.IsOk()) << FormatError(tiny.GetError());
}

TEST_F(ForwardBloom, SymmetricPulseWidensWithRadiusAndKeepsEnergyAcrossPixelMotion) {
    using namespace duct;
    // Keep the odd sampling phase without clipping the wide halo at the viewport perimeter.
    constexpr render::Extent2D extent{257, 257};
    constexpr std::uint32_t center = extent.width / 2;
    auto pixels = PatternPixels(extent, 0.05F);
    const auto setPulse = [&](std::uint32_t x, float value) {
        std::fill_n(pixels.begin() + (center * extent.width + x) * 4U, 3,
                    math::FloatToHalfBits(value));
    };
    setPulse(center, 120.0F);
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    const auto view = View(extent);
    auto baseline = Draw({view}, 0);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 4.0F;
    exposure_->bloomFilterRadius = 0.25F;
    auto narrow = Draw({view}, 11);
    ASSERT_TRUE(narrow.IsOk()) << FormatError(narrow.GetError());
    exposure_->bloomFilterRadius = 2.0F;
    BloomTonemapInputs tonemap(*setup_->context.device);
    auto wide = Draw({view}, 11, nullptr, {}, &tonemap);
    ASSERT_TRUE(wide.IsOk()) << FormatError(wide.GetError());
    const auto metrics = [&](const ViewportReadback& image) {
        double sum = 0, secondMoment = 0;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const double dx = double(x) - center, dy = double(y) - center;
                const auto signal =
                    int(ReadPixel(image, x, y).r) - ReadPixel(baseline.Unwrap(), x, y).r;
                sum += signal;
                secondMoment += signal * (dx * dx + dy * dy);
            }
        }
        return std::pair{sum, std::sqrt(secondMoment / sum)};
    };
    int symmetry = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            // The read shader stores RGB in words 0, 2 and 3; word 1 is the packed normal.
            for (const unsigned channel : {0U, 2U, 3U}) {
                const int code = tonemap.UnditheredCode(x, y, channel);
                symmetry =
                    (std::max)({symmetry,
                                std::abs(code - tonemap.UnditheredCode(2 * center - x, y, channel)),
                                std::abs(code - tonemap.UnditheredCode(x, 2 * center - y, channel)),
                                std::abs(code - tonemap.UnditheredCode(y, x, channel))});
            }
        }
    }
    EXPECT_LE(symmetry, 1);
    const auto [narrowEnergy, narrowRadius] = metrics(narrow.Unwrap());
    const auto [wideEnergy, wideRadius] = metrics(wide.Unwrap());
    EXPECT_GT(wideEnergy, 0.0);
    EXPECT_GT(wideRadius, narrowRadius * 1.10);
    std::filesystem::path evidence;
#ifdef _MSC_VER
    char* output = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&output, &length, "DUCT_BLOOM_EVIDENCE_DIR"), 0);
    if (output)
        evidence = output;
    std::free(output);
#else
    if (const char* output = std::getenv("DUCT_BLOOM_EVIDENCE_DIR"))
        evidence = output;
#endif
    if (!evidence.empty()) {
        const auto name = kBackend == rhi::Backend::D3D12 ? "d3d12.rgba" : "vulkan.rgba";
        std::ofstream file(evidence / name, std::ios::binary);
        const auto& bytes = wide.Unwrap().pixels;
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        ASSERT_TRUE(file.good());
    }

    std::printf(
        "[Bloom pulse] undithered symmetry=%d/255 radius %.2f -> %.2f px; centered energy %.0f\n",
        symmetry, narrowRadius, wideRadius, wideEnergy);
    for (float shift : {0.5F, 1.0F}) {
        SCOPED_TRACE(shift);
        // A fractional translation splits the same subpixel source energy across its two texels.
        setPulse(center, 0.05F + (120.0F - 0.05F) * (1.0F - shift));
        setPulse(center + 1, 0.05F + (120.0F - 0.05F) * shift);
        ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
        exposure_->bloomEnabled = false;
        baseline = Draw({view}, 0);
        ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        exposure_->bloomEnabled = true;
        const auto shifted = Draw({view}, 11);
        ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
        const auto [shiftedEnergy, shiftedRadius] = metrics(shifted.Unwrap());
        EXPECT_GT(shiftedEnergy, wideEnergy * 0.65);
        EXPECT_LT(shiftedEnergy, wideEnergy * 1.35);
        std::printf("[Bloom pulse] shift=%.1f px energy %.0f (radius %.2f px)\n",
                    static_cast<double>(shift), shiftedEnergy, shiftedRadius);
    }
}

TEST_F(ForwardBloom, ThresholdKneeAndMipNormalizationComposeInExposedLinearSpace) {
    using namespace duct;
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 1.5F;
    exposure_->bloomThreshold = 1.0F;
    exposure_->bloomSoftKnee = 0.5F;
    const auto aces = [](double v) {
        return std::clamp(v * (2.51 * v + 0.03) / (v * (2.43 * v + 0.59) + 0.14), 0.0, 1.0);
    };
    unsigned last = 0;
    for (float gray : {0.40F, 0.50F, 0.75F, 1.00F, 1.25F, 1.50F, 1.75F}) {
        SCOPED_TRACE(gray);
        ASSERT_TRUE(SetGray(gray, *exposure_).IsOk());
        const auto image = Draw({View({129, 129})}, 11);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const double measured = math::HalfBitsToFloat(math::FloatToHalfBits(gray));
        const double soft = std::clamp(measured - 0.5, 0.0, 1.0);
        const double radiance = measured + 1.5 * (std::max)(soft * soft / 2, measured - 1);
        const auto encoded = ReadPixel(image.Unwrap(), 64, 64).r;
        EXPECT_NEAR(encoded, 255 * aces(radiance), 1.0);
        EXPECT_GE(encoded, last);
        last = encoded;
    }
    exposure_->bloomThreshold = 0.0F;
    ASSERT_TRUE(SetGray(0.3F, *exposure_).IsOk());
    auto one = Draw({View({3, 3})}, 1);
    auto six = Draw({View({128, 128})}, 11);
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    ASSERT_TRUE(six.IsOk()) << FormatError(six.GetError());
    const auto expected = 255 * aces(2.5 * math::HalfBitsToFloat(math::FloatToHalfBits(.3F)));
    EXPECT_NEAR(ReadPixel(one.Unwrap(), 1, 1).r, expected, 1.0);
    EXPECT_NEAR(ReadPixel(six.Unwrap(), 64, 64).r, expected, 1.0);
    EXPECT_NEAR(ReadPixel(one.Unwrap(), 1, 1).r, ReadPixel(six.Unwrap(), 64, 64).r, 1.0);
}

TEST_F(ForwardBloom, LocalNonFiniteInputDoesNotPoisonTheHdrPyramid) {
    using namespace duct;
    constexpr render::Extent2D extent{128, 128};
    auto pixels = PatternPixels(extent, 0.25F);
    const auto view = View(extent);
    exposure_->bloomEnabled = true;
    exposure_->bloomThreshold = 0.5F;
    exposure_->bloomSoftKnee = 0.0F;
    exposure_->bloomIntensity = 4.0F;
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    auto reference = Draw({view}, 11);
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());

    for (std::size_t x : {42U, 86U})
        std::fill_n(pixels.begin() + (64U * extent.width + x) * 4U, 3,
                    static_cast<std::uint16_t>(x == 42 ? 0x7c00 : 0x7e00));
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    auto image = Draw({view}, 11);
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    std::size_t damagedPixels = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y)
        for (std::uint32_t x = 0; x < extent.width; ++x)
            if (std::abs(int(ReadPixel(image.Unwrap(), x, y).r) -
                         ReadPixel(reference.Unwrap(), x, y).r) > 1)
                ++damagedPixels;
    EXPECT_LE(damagedPixels, 2U);
}

TEST_F(ForwardBloom, AutoExposureMeterAndBloomSeeTheSameFrameExposureAtHundredfoldRadiance) {
    using namespace duct;
    exposure_->exposureMode = scene::ExposureMode::Auto;
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 2.0F;
    exposure_->bloomThreshold = 0.1F;
    auto view = View();
    view.exposureContext.cameraCut = true;
    ASSERT_TRUE(SetGray(.3F, *exposure_).IsOk());
    auto low = Meter({view});
    ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());
    ASSERT_TRUE(SetGray(30.0F, *exposure_).IsOk());
    auto high = Meter({view});
    ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
    EXPECT_EQ(low.Unwrap().reductions, 1U);
    EXPECT_EQ(high.Unwrap().reductions, 1U);
    EXPECT_NEAR(low.Unwrap().Exposure() / high.Unwrap().Exposure(), 100.0F, 0.1F);
    const int a = ReadPixel(low.Unwrap().display, 64, 64).r;
    const int b = ReadPixel(high.Unwrap().display, 64, 64).r;
    EXPECT_NEAR(a, b, .05 * a);
    EXPECT_GT(a, 95); // Neutral gray after the exposure meter alone is about 68/255.
    std::printf("[Bloom Auto Exposure] radiance .3 vs 30: %d vs %d /255\n", a, b);
}

TEST_F(ForwardBloom, FrameSlotBindingsAreReusedAndDetachedOutputRetires) {
    using namespace duct;
    exposure_->bloomEnabled = true;
    ASSERT_TRUE(SetGray(1.3F, *exposure_).IsOk());
    auto main = View();
    auto second = View({96, 96});
    second.outputId.value = "bloom.aux";
    auto& gpu = *setup_->context.gpuRuntime;
    std::vector<PyramidHandles> texturesBySlot;
    const auto inspect = [&](rhi::FrameResourceContext frame, PyramidHandles textures) {
        if (texturesBySlot.empty())
            texturesBySlot.resize(frame.framesInFlight);
        ASSERT_LT(frame.frameSlot, texturesBySlot.size());
        ASSERT_EQ(textures.size(), 20U);
        auto& cached = texturesBySlot[frame.frameSlot];
        if (cached.empty())
            cached = std::move(textures);
        else
            EXPECT_EQ(textures, cached);
    };
    const auto records = [&] {
        const auto report = gpu.CaptureLeakReport();
        std::vector<std::pair<std::uint32_t, std::uint32_t>> live;
        for (const auto& record : report.descriptorAllocations)
            if (record.debugName == "bloom_compute")
                live.emplace_back(record.handleIndex, record.handleGeneration);
        std::ranges::sort(live);
        return live;
    };
    auto first = Draw({main, second}, 20, nullptr, inspect);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    const auto slots = texturesBySlot.size();
    ASSERT_GT(slots, 0U);
    for (std::size_t i = 1; i < slots; ++i) {
        auto frame = Draw({main, second}, 20, nullptr, inspect);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    const auto warm = records();
    ASSERT_EQ(warm.size(), 20U * slots);
    for (std::size_t i = 0; i < 3 * slots; ++i) {
        auto frame = Draw({main, second}, 20, nullptr, inspect);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        EXPECT_EQ(records(), warm);
    }
    main.extent = {49, 65};
    const auto resized = Draw({main}, 7);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    const auto remaining = records();
    EXPECT_LT(remaining.size(), warm.size());
    exposure_->bloomEnabled = false;
    auto off = Draw({main}, 0);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    exposure_->bloomEnabled = true;
    auto back = Draw({main}, 7);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels, resized.Unwrap().pixels);
    auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    scene_.reset();
    gpu.CollectRetired();
    EXPECT_TRUE(records().empty());
    std::printf("[Bloom slots] warmed=%zu retired output leaves=%zu; shutdown=%zu\n", warm.size(),
                remaining.size(), records().size());
}

class ForwardBloomTiming : public ForwardBloom {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardBloomTiming, ReportsGpuTimestampCostAt1080p) {
    using namespace duct;
    ASSERT_TRUE(SetGray(2.0F, *exposure_).IsOk());
    exposure_->bloomEnabled = true;
    auto timer = app::GpuFrameTimer::Create(*setup_->context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    std::vector<double> milliseconds;
    for (int i = 0; i < 28; ++i) {
        const auto frame = Draw({View({1920, 1080})}, 11, timer.Unwrap().get());
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        double ns = 0;
        std::size_t passes = 0;
        for (const auto& pass : latest.passes) {
            if (pass.name.starts_with("bloom_")) {
                ns += pass.gpuNs;
                ++passes;
            }
        }
        ASSERT_EQ(passes, 11U);
        milliseconds.push_back(ns / 1.0e6);
    }
    std::ranges::sort(milliseconds);
    std::printf("[Bloom timing] 1920x1080 n=%zu P50=%.3f ms P95=%.3f ms\n", milliseconds.size(),
                (milliseconds[11] + milliseconds[12]) * .5, milliseconds[22]);
}

TEST_F(ForwardAutoExposure, ConstantGrayUsesActualHalfFloatAndSameFrameTonemap) {
    using namespace duct;
    for (float gray : {0.125F, 0.73F, 8.0F}) {
        SCOPED_TRACE(gray);
        ASSERT_TRUE(SetGray(gray, *exposure_).IsOk());
        auto view = View();
        view.exposureContext.cameraCut = true;
        auto frame = Meter({view});
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const float stored = math::HalfBitsToFloat(math::FloatToHalfBits(gray));
        const float measured = frame.Unwrap().Exposure();
        EXPECT_NEAR(stored * measured, .18F, 2e-6F);
        EXPECT_EQ(frame.Unwrap().words[0][1026], 1U);
        EXPECT_NEAR(ReadPixel(frame.Unwrap().display, 32, 32).r, .266899F * 255, 1);
        std::cout << "constant gray " << stored << ", multiplier " << measured << ", error "
                  << std::abs(stored * measured - .18F) << '\n';
    }
}

TEST_F(ForwardAutoExposure, HalfLivesClampDeltaAndPreserveAnAbortedCut) {
    using namespace duct;
    constexpr float dark = .125F, bright = 2.0F;
    const float base = std::log2(dark / .18F);
    auto view = View();
    ASSERT_TRUE(SetGray(dark, *exposure_).IsOk());
    auto initial = Meter({view});
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    EXPECT_NEAR(initial.Unwrap().EV(), base, 1e-5F);
    ASSERT_TRUE(SetGray(bright, *exposure_).IsOk());
    for (int i = 1; i <= 10; ++i) {
        // Ordinary movement is not a cut: only the view matrix changes.
        std::get<render_runtime::ViewExternalCamera>(view.camera).view.cameraPosition.x += .01F;
        auto frame = Meter({view}, .1F);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 10) {
            EXPECT_NEAR(frame.Unwrap().EV() - base, 3.5F, 1e-4F);
            std::cout << "bright adaptation " << frame.Unwrap().EV() - base << " EV\n";
        }
    }
    view.exposureContext.cameraCut = true;
    const auto discarded = Meter({view}, 0.0F, true);
    ASSERT_TRUE(discarded.IsErr());
    EXPECT_EQ(discarded.GetError().Code(), ErrorCode::OperationCancelled);
    view.exposureContext.cameraCut = false;
    auto cut = Meter({view});
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_NEAR(cut.Unwrap().EV() - base, 4.0F, 1e-5F);
    ASSERT_TRUE(SetGray(dark, *exposure_).IsOk());
    for (int i = 1; i <= 10; ++i) {
        auto frame = Meter({view}, .1F);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 10) {
            EXPECT_NEAR(frame.Unwrap().EV() - base, 2.0F, 1e-4F);
            std::cout << "dark adaptation " << frame.Unwrap().EV() - base << " EV\n";
        }
    }
    const auto afterReset = [&](float dt) -> Result<MeteredFrame> {
        view.exposureContext.cameraCut = true;
        DUCT_TRY(SetGray(dark, *exposure_));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto reset, Meter({view}));
        view.exposureContext.cameraCut = false;
        DUCT_TRY(SetGray(bright, *exposure_));
        return Meter({view}, dt);
    };
    const auto slow = afterReset(3.0F);
    const auto normal = afterReset(.1F);
    ASSERT_TRUE(slow.IsOk()) << FormatError(slow.GetError());
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    EXPECT_EQ(slow.Unwrap().words[0][1024], normal.Unwrap().words[0][1024]);
}

TEST_F(ForwardAutoExposure, WeightedHighlightsAndFractionalBucketClipping) {
    using namespace duct;
    constexpr render::Extent2D size{20, 20};
    const auto background = math::FloatToHalfBits(.5F);
    const auto hot = math::FloatToHalfBits(8192.0F);
    constexpr std::uint16_t alpha = 0x3c00;
    std::vector<std::uint16_t> pixels(size.width * size.height * 4);
    for (const int start : {-1, 0, 9}) {
        for (std::uint32_t x = 0; x < size.width; ++x) {
            for (std::uint32_t y = 0; y < size.height; ++y) {
                const auto pixel = std::size_t{y * size.width + x} * 4;
                const bool highlight =
                    start == 0 ? y == 0 : start == 9 && x >= 8 && x < 12 && y >= 8 && y < 13;
                const auto gray = highlight ? hot : background;
                std::ranges::copy(std::array{gray, gray, gray, alpha}, pixels.begin() + pixel);
            }
        }
        auto frame = Raw(pixels, size);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const float multiplier = frame.Unwrap().Exposure();
        EXPECT_NEAR(multiplier, .36F, 2e-6F);
        std::cout << "highlight placement " << start << ", multiplier " << multiplier << '\n';
    }
    std::array<std::uint32_t, 1027> seed{};
    for (const auto row :
         std::array{std::array{92U, 20U, 0x3e000000U}, std::array{106U, 60U, 0x3f000000U},
                    std::array{120U, 20U, 0x40000000U}}) {
        seed[row[0]] = row[1];
        seed[512 + row[0]] = seed[768 + row[0]] = row[2];
    }
    auto clipped = Raw({}, {}, seed, 1000, 8500);
    ASSERT_TRUE(clipped.IsOk()) << FormatError(clipped.GetError());
    const float mean = clipped.Unwrap().EV() + std::log2(.18F);
    constexpr float expected = (-3.0F * 10 - 1.0F * 60 + 1.0F * 5) / 75;
    EXPECT_NEAR(mean, expected, 1e-5F);
    std::cout << "partial buckets log2 mean " << mean << ", error " << std::abs(mean - expected)
              << '\n';
}

TEST_F(ForwardAutoExposure, NaNAndInfinityAreNeverMetered) {
    using namespace duct;
    constexpr std::uint16_t nan = 0x7e00, inf = 0x7c00, negativeInf = 0xfc00;
    const std::array<std::uint16_t, 16> rgbs{nan,    0x4000, 0x4000, 0,      0x4000,      inf,
                                             0x4000, 0,      0x4000, 0x4000, negativeInf, 0,
                                             0,      0,      0,      inf};
    auto frame = Raw(rgbs, {4, 1});
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    EXPECT_EQ(frame.Unwrap().words[0][1026], 0U);
    EXPECT_EQ(frame.Unwrap().EV(), 0.0F);
    EXPECT_EQ(frame.Unwrap().Exposure(), 1.0F);
}

TEST_F(ForwardAutoExposure, BlackPreservesHistoryAndFourKHasExactIntegerBuckets) {
    using namespace duct;
    ASSERT_TRUE(SetGray(0.0F, *exposure_).IsOk());
    const auto view = View();
    auto black = Meter({view});
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());
    EXPECT_EQ(black.Unwrap().Exposure(), 1.0F);
    EXPECT_EQ(black.Unwrap().words[0][1026], 0U);
    ASSERT_TRUE(SetGray(.75F, *exposure_).IsOk());
    const auto fourK = View({3840, 2160});
    std::uint32_t expectedWeight = 0;
    for (int y = 0; y < 2160; ++y) {
        const double py = (2 * y + 1) / 2160.0 - 1;
        for (int x = 0; x < 3840; ++x) {
            const double px = (2 * x + 1) / 3840.0 - 1;
            const double t = (std::max)(0.0, 1.0 - (px * px + py * py));
            expectedWeight += 4U + static_cast<std::uint32_t>(std::lround(4 * t * t * (3 - 2 * t)));
        }
    }
    constexpr std::uint32_t bucket = 110, moment = 52;
    std::uint32_t ev = 0;
    for (int i = 0; i < 2; ++i) {
        auto hdr = Meter({fourK});
        ASSERT_TRUE(hdr.IsOk()) << FormatError(hdr.GetError());
        const auto& words = hdr.Unwrap().words[0];
        EXPECT_EQ(words[bucket], expectedWeight);
        EXPECT_EQ(words[256 + bucket], expectedWeight * moment);
        EXPECT_EQ(words[1026], 1U);
        EXPECT_NEAR(hdr.Unwrap().Exposure() * .75F, .18F, 2e-6F);
        ev = words[1024];
        std::cout << "4K H=" << words[bucket] << ", M=" << words[256 + bucket] << '\n';
    }
    ASSERT_TRUE(SetGray(0.0F, *exposure_).IsOk());
    auto retained = Meter({view});
    ASSERT_TRUE(retained.IsOk()) << FormatError(retained.GetError());
    EXPECT_EQ(retained.Unwrap().words[0][1024], ev);
    EXPECT_EQ(retained.Unwrap().words[0][1026], 1U);
}

TEST_F(ForwardAutoExposure, ViewsAndPlayWorldAreIndependentAndProbePreviewFreezesExposure) {
    using namespace duct;
    ASSERT_TRUE(SetGray(.125F, *exposure_).IsOk());
    ecs::World playWorld;
    scene::World playScene(playWorld);
    scene::ComputeWorldTransforms playTransforms(playWorld);
    camera::CameraSystem cameraSystem(playWorld);
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    ASSERT_TRUE(scene_->scene.CloneTo(playScene).IsOk());
    scene::EnvironmentComponent* playEnvironment = nullptr;
    playWorld.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, auto& value) { playEnvironment = &value; });
    ASSERT_NE(playEnvironment, nullptr);
    ASSERT_TRUE(SetGray(8.0F, *playEnvironment).IsOk());
    const auto firstCamera = playScene.CreateEntity().Unwrap();
    const auto secondCamera = playScene.CreateEntity().Unwrap();
    ASSERT_TRUE(playWorld
                    .AddComponent<camera::CameraComponent>(firstCamera,
                                                           camera::CameraComponent{.priority = 1})
                    .IsOk());
    auto other = playWorld.AddComponent<camera::CameraComponent>(secondCamera);
    ASSERT_TRUE(other.IsOk());
    auto attached = scene_->runtime->AttachWorld({.world = &playWorld,
                                                  .sceneWorld = &playScene,
                                                  .computeWorldTransforms = &playTransforms,
                                                  .cameraSystem = &cameraSystem});
    ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
    const auto world = render_runtime::ViewAttachedWorld{attached.Unwrap()};
    auto main = View();
    auto play = main;
    play.outputId = {"exposure.play"};
    play.world = world;
    const auto id = playScene.GetSceneId(playScene.CreateEntity().Unwrap()).value();
    auto preview = main;
    preview.irradianceProbePreview = id;
    auto noHistory = Meter({preview});
    EXPECT_TRUE(noHistory.IsOk()) << FormatError(noHistory.GetError());
    if (noHistory.IsOk()) {
        EXPECT_EQ(noHistory.Unwrap().words[0][1025], 0U); // No buffer imported.
        EXPECT_EQ(noHistory.Unwrap().reductions, 0U);
        EXPECT_NEAR(ReadPixel(noHistory.Unwrap().display, 32, 32).r, AcesByte(.125F), 1);
    }
    auto both = Meter({main, play});
    auto reversed = Meter({play, main});
    EXPECT_TRUE(both.IsOk()) << FormatError(both.GetError());
    EXPECT_TRUE(reversed.IsOk()) << FormatError(reversed.GetError());
    if (both.IsOk() && reversed.IsOk()) {
        EXPECT_NEAR(both.Unwrap().Exposure(0), 1.44F, 2e-6F);
        EXPECT_NEAR(both.Unwrap().Exposure(1), .0225F, 2e-6F);
        EXPECT_EQ(both.Unwrap().words[0][1025], reversed.Unwrap().words[1][1025]);
        EXPECT_EQ(both.Unwrap().words[1][1025], reversed.Unwrap().words[0][1025]);
        EXPECT_NEAR(ReadPixel(reversed.Unwrap().display, 32, 32).r, .266899F * 255, 1);
        std::cout << "view multipliers " << both.Unwrap().Exposure(0) << " and "
                  << both.Unwrap().Exposure(1) << '\n';
    }

    auto check = [&](auto view, float expected, std::size_t reductions, float dt = 0.0F) {
        auto frame = Meter({view}, dt);
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (frame.IsOk()) {
            EXPECT_NEAR(frame.Unwrap().Exposure(), expected, 2e-6F);
            EXPECT_EQ(frame.Unwrap().reductions, reductions);
        }
    };
    const auto buffers = [&] {
        auto& gpu = *setup_->context.gpuRuntime;
        gpu.CollectRetired();
        return std::ranges::count(gpu.CaptureLeakReport().poolAllocations, "exposure_history",
                                  &gpu_runtime::LiveRecord::debugName);
    };
    EXPECT_EQ(buffers(), 2);
    check(main, 1.44F, 1U); // Close the second output; the surviving history is unchanged.
    EXPECT_EQ(buffers(), 1);
    main.irradianceProbePreview = id;
    EXPECT_TRUE(SetGray(.5F, *exposure_).IsOk());
    check(main, 1.44F, 0U, .1F); // History is read but no metering passes are recorded.
    main.world = world;
    auto pendingReset = Meter({main});
    EXPECT_TRUE(pendingReset.IsOk()) << FormatError(pendingReset.GetError());
    if (pendingReset.IsOk()) {
        EXPECT_EQ(pendingReset.Unwrap().reductions, 0U);
        EXPECT_EQ(pendingReset.Unwrap().words[0][1026], 0U); // No buffer imported.
        EXPECT_NEAR(ReadPixel(pendingReset.Unwrap().display, 32, 32).r, AcesByte(8.0F), 1);
    }
    main.irradianceProbePreview = {};
    check(main, .0225F, 1U); // Pending reset is consumed only when this view meters.
    main.camera = render_runtime::ViewEcsCamera{};
    check(main, .0225F, 1U);
    EXPECT_TRUE(SetGray(.25F, *playEnvironment).IsOk());
    check(main, .0225F, 1U); // Same ECS camera with dt == 0 retains exposure.
    other.Unwrap().get().priority = 2;
    check(main, .72F, 1U); // The active ECS entity changed, not the camera pose.
    main.world = render_runtime::ViewMainWorld{};
    main.camera = View().camera;
    check(main, .36F, 1U);
    main.indirectLightingView = render::IndirectLightingView::AOOnly;
    exposure_->compensationEV = -8.0F;
    auto aoLow = Meter({main});
    exposure_->compensationEV = 8.0F;
    auto aoHigh = Meter({main});
    EXPECT_TRUE(aoLow.IsOk()) << FormatError(aoLow.GetError());
    EXPECT_TRUE(aoHigh.IsOk()) << FormatError(aoHigh.GetError());
    if (aoLow.IsOk() && aoHigh.IsOk()) {
        EXPECT_EQ(aoLow.Unwrap().reductions, 0U);
        EXPECT_EQ(aoHigh.Unwrap().reductions, 0U);
        EXPECT_EQ(aoLow.Unwrap().display.pixels, aoHigh.Unwrap().display.pixels);
    }
    EXPECT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
}

TEST_F(ForwardAutoExposure, RecreatingTonemapFormatPreservesCommittedExposure) {
    using namespace duct;
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    const auto& shaders = *scene_->shaderLibrary;
    const auto findShader = [&](shader::Stage stage) {
        return shaders.FindVariantStage(
            {.shader = {"postprocess.tonemap"}, .variant = "default", .entryPoint = {"main"}},
            stage, device.GetBackend());
    };
    auto vertex = findShader(shader::Stage::Vertex);
    auto fragment = findShader(shader::Stage::Fragment);
    ASSERT_TRUE(vertex.IsOk());
    ASSERT_TRUE(fragment.IsOk());
    postprocess::PostChain chain;
    ASSERT_TRUE(
        chain
            .Configure({.gpuRuntime = &gpu,
                        .tonemapVertexShader = {.format = vertex.Unwrap().bytecode.format,
                                                .bytecode = vertex.Unwrap().bytecode.bytes},
                        .tonemapFragmentShader = {.format = fragment.Unwrap().bytecode.format,
                                                  .bytecode = fragment.Unwrap().bytecode.bytes},
                        .shaders = &shaders})
            .IsOk());
    exposure_->exposureMode = scene::ExposureMode::Manual;
    rhi::TextureHandle source{};
    std::array<rhi::TextureHandle, 2> outputs{};
    constexpr auto hdrFormat = rhi::Format::R16G16B16A16_SFloat;
    constexpr auto sourceUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto outputUsage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled |
                                 rhi::TextureUsage::TransferDst;
    const auto result = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(source,
                        gpu.CreateTexture(
                            {.width = 1, .height = 1, .format = hdrFormat, .usage = sourceUsage}));
        constexpr std::array formats{rhi::Format::R8G8B8A8_UNorm, rhi::Format::B8G8R8A8_UNorm};
        for (std::size_t i = 0; i < formats.size(); ++i) {
            const auto format = formats[i];
            DUCT_TRY_ASSIGN(outputs[i],
                            gpu.CreateTexture(
                                {.width = 1, .height = 1, .format = format, .usage = outputUsage}));
            const std::array<std::byte, 4> initialDisplay{};
            DUCT_TRY_ASSIGN(auto outputUpload, gpu.UploadTexture2D({.dst = outputs[i],
                                                                    .width = 1,
                                                                    .height = 1,
                                                                    .format = format,
                                                                    .data = initialDisplay}));
            DUCT_TRY(gpu.ConsumeUpload(outputUpload));
            const auto gray = math::FloatToHalfBits(i == 0 ? .125F : 8.0F);
            const std::array pixels{gray, gray, gray, std::uint16_t{0x3c00}};
            DUCT_TRY_ASSIGN(auto ticket,
                            gpu.UploadTexture2D({.dst = source,
                                                 .width = 1,
                                                 .height = 1,
                                                 .format = hdrFormat,
                                                 .data = std::as_bytes(std::span{pixels})}));
            DUCT_TRY(gpu.ConsumeUpload(ticket));
            DUCT_TRY(chain.Prepare(format));
            const auto output = View().outputId;
            const render::OutputId key{"exposure.format"};
            auto frame = Meter(
                {View()}, 0.0F, false,
                [&](frame_graph::Graph& graph) -> Result<void> {
                    using namespace frame_graph;
                    auto& builder = graph.GetBuilder();
                    auto identity =
                        scene_->runtime->GetPublishedSceneColor(output)->texture.identity;
                    identity.outputId = key;
                    const auto input = builder.ImportTexture(
                        "format test HDR", source,
                        {.width = 1,
                         .height = 1,
                         .usage = sourceUsage,
                         .format = hdrFormat,
                         .initialState = rhi::ResourceState::ShaderRead,
                         .importedOwnership = ImportedResourceOwnership::ExternalOwner,
                         .lifetime = FrameResourceLifetime::ImportedPersistent,
                         .outputKind = FrameOutputKind::Offscreen,
                         .outputPolicy = FrameOutputPolicy::SameFrame});
                    const auto display = builder.ImportTexture(
                        "format test display", outputs[i],
                        {.width = 1,
                         .height = 1,
                         .usage = outputUsage,
                         .format = format,
                         .initialState = rhi::ResourceState::ShaderRead,
                         .importedOwnership = ImportedResourceOwnership::ExternalOwner,
                         .lifetime = FrameResourceLifetime::ImportedPersistent,
                         .outputKind = FrameOutputKind::Offscreen,
                         .outputPolicy = FrameOutputPolicy::SameFrame});
                    const render::ColorGraphBinding hdr{.texture = {.identity = identity,
                                                                    .scope = builder.GetScope(),
                                                                    .resource = input,
                                                                    .extent = {1, 1},
                                                                    .format = hdrFormat}};
                    const render::ColorGraphBinding ldr{.texture = {.identity = identity,
                                                                    .scope = builder.GetScope(),
                                                                    .resource = display,
                                                                    .extent = {1, 1},
                                                                    .format = format},
                                                        .colorDomain =
                                                            render::ColorDomain::DisplayAcesUnorm};
                    DUCT_TRY_ASSIGN(auto buffer, chain.AppendExposure(graph, hdr, {}, {}, false,
                                                                      {-16.0F, 24.0F, 0.0F, 0.0F,
                                                                       3.0F, 1.0F, 500, 9000}));
                    DUCT_TRY_ASSIGN([[maybe_unused]] auto image,
                                    chain.Build(graph, hdr, ldr, true, 1.0F, 0, buffer));
                    return chain.BindPhysicalized(key, source, {});
                },
                key.value);
            chain.EndFrame(frame.IsOk(), {.progress = device.GetLastSubmittedGpuProgress()});
            DUCT_TRY_ASSIGN(auto measured, std::move(frame));
            EXPECT_NEAR(measured.Exposure(), 1.44F, 2e-6F)
                << "dt=0 must keep the previous exposure after the display PSO changes format";
            std::cout << "display format " << i << ", multiplier " << measured.Exposure() << '\n';
        }
        return Result<void>::Ok();
    }();
    chain.DestroyResourcesOrFatal();
    auto completed = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "format exposure regression");
    ASSERT_TRUE(completed.IsOk());
    if (source.IsValid())
        EXPECT_TRUE(gpu.RetireTexture(source, completed.Unwrap()).IsOk());
    for (auto output : outputs)
        if (output.IsValid())
            EXPECT_TRUE(gpu.RetireTexture(output, completed.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
}

} // namespace duct::tests::rendering::forward_fixture
