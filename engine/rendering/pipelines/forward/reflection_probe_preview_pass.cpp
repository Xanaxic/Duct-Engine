#include "reflection_probe_preview_pass.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/reflection_probe_preview.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "forward_shader_layout.h"
#include <algorithm>
#include <array>

namespace duct::render_pipeline_forward {
auto ReflectionProbePreviewPass::Create(rhi::Device& device, gpu_runtime::Runtime& gpu,
                                        const shader::Library& shaders,
                                        rhi::BindGroupLayoutHandle frameLayout, rhi::Format color,
                                        rhi::Format depth)
    -> Result<std::unique_ptr<ReflectionProbePreviewPass>> {
    auto pass = std::unique_ptr<ReflectionProbePreviewPass>(new ReflectionProbePreviewPass());
    pass->device_ = &device;
    pass->gpu_ = &gpu;
    const shader::VariantKey key{.shader = {"scene_renderer.reflection_probe_preview"},
                                 .variant = "default",
                                 .entryPoint = {"main"}};
    DUCT_TRY_ASSIGN(auto vertex,
                    shaders.FindVariantStage(key, shader::Stage::Vertex, device.GetBackend()));
    DUCT_TRY_ASSIGN(auto fragment,
                    shaders.FindVariantStage(key, shader::Stage::Fragment, device.GetBackend()));
    DUCT_TRY_ASSIGN(pass->vertex_, LoadShaderModule(device, vertex, "reflection_probe_preview_vs"));
    DUCT_TRY_ASSIGN(pass->fragment_,
                    LoadShaderModule(device, fragment, "reflection_probe_preview_ps"));
    const std::array bindings{
        rhi::BindGroupLayoutEntry{.binding = 0,
                                  .type = rhi::BindingType::CombinedImageSampler,
                                  .stages = rhi::ShaderStageMask::Fragment}};
    DUCT_TRY_ASSIGN(pass->cubeLayout_,
                    device.CreateBindGroupLayout(
                        {.bindings = bindings, .debugName = "reflection_probe_preview_cube"}));
    const std::array layouts{frameLayout, pass->cubeLayout_};
    const std::array pushes{rhi::PushConstantRange{.stages = rhi::ShaderStageMask::Vertex |
                                                             rhi::ShaderStageMask::Fragment,
                                                   .offset = 0,
                                                   .size = 48}};
    DUCT_TRY_ASSIGN(pass->layout_,
                    device.CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                 .pushConstantRanges = pushes,
                                                 .debugName = "reflection_probe_preview_layout"}));
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = pass->vertex_;
    desc.fragmentShader = pass->fragment_;
    desc.pipelineLayout = pass->layout_;
    desc.colorAttachmentFormat = color;
    desc.depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthCompareOp = rhi::CompareOp::LessOrEqual,
                         .depthAttachmentFormat = depth};
    desc.debugName = "reflection_probe_preview";
    DUCT_TRY_ASSIGN(pass->pipeline_, device.CreateGraphicsPipeline(desc));
    return Result<std::unique_ptr<ReflectionProbePreviewPass>>::Ok(std::move(pass));
}
ReflectionProbePreviewPass::~ReflectionProbePreviewPass() {
    if (!device_)
        return;
    if (!device_->IsDeviceLost()) {
        for (auto& [id, slots] : bindings_)
            for (auto& slot : slots)
                for (auto& binding : slot) {
                    if (!binding.group.IsValid())
                        continue;
                    auto retired = gpu_runtime::RetireAfterCompletedWork(
                        *gpu_, binding.group, "reflection_probe_preview_binding");
                    if (retired.IsErr())
                        Fatal("ReflectionProbePreview", retired.GetError());
                }
        device_->DestroyGraphicsPipeline(pipeline_);
        device_->DestroyPipelineLayout(layout_);
        device_->DestroyBindGroupLayout(cubeLayout_);
        device_->DestroyShaderModule(vertex_);
        device_->DestroyShaderModule(fragment_);
    }
}
auto ReflectionProbePreviewPass::Prepare(std::span<const core::SceneEntityId> requested,
                                         const scene_renderer::RenderSceneFrame& scene,
                                         resource::Registry& resources,
                                         render_residency::Manager& residency,
                                         render_residency::UploadTransaction& upload)
    -> Result<std::vector<ReflectionProbePreviewDraw>> {
    std::vector<ReflectionProbePreviewDraw> draws;
    if (requested.empty())
        return Result<std::vector<ReflectionProbePreviewDraw>>::Ok(std::move(draws));
    using Probe = scene_renderer::RenderReflectionProbe;
    std::unordered_map<core::SceneEntityId, const Probe*, core::SceneEntityIdHash> authors,
        previews;
    for (const auto& probe : scene.scene.reflectionProbes)
        authors.emplace(probe.sceneEntity, &probe);
    if (scene.scene.reflectionPreview)
        for (const auto& probe : *scene.scene.reflectionPreview)
            previews.emplace(probe.sceneEntity, &probe);
    for (auto id : requested) {
        const auto found = authors.find(id);
        if (found == authors.end())
            continue;
        const auto* author = found->second;
        const auto offered = previews.find(id);
        const auto* probe = offered != previews.end() ? offered->second : author;
        const auto bounds = render::ReflectionProbePreviewBounds(
            author->capturePosition, scene.view.camera.viewProjectionMatrix,
            scene.view.camera.cameraPosition);
        if (!bounds)
            continue;
        const bool sample = author->status != scene_renderer::ReflectionProbeStatus::Invalid &&
                            probe->status == scene_renderer::ReflectionProbeStatus::Ready &&
                            !probe->resource.IsNull();
        rhi::CombinedImageSamplerBinding image;
        if (sample) {
            DUCT_TRY_ASSIGN(auto cpu, resources.Get(probe->resource));
            DUCT_TRY_ASSIGN(auto resident, residency.GetOrUploadReflectionProbe(
                                               probe->resource, cpu.get(), &upload));
            image = {resident.get().cubemap.texture, resident.get().cubemap.sampler};
        } else {
            // The placeholder is analytical; residency supplies a valid unused cube descriptor.
            DUCT_TRY_ASSIGN(auto inert,
                            residency.GetInertEnvironment(
                                render_residency::EnvironmentPolicy::AllowNoEnvironment, &upload));
            image = {inert.get().envCubemap.texture, inert.get().envCubemap.sampler};
        }
        const auto& c = author->capturePosition;
        draws.push_back({.centerRadius = {c.x, c.y, c.z, render::kReflectionProbePreviewRadius},
                         .bounds = *bounds,
                         .options = {sample ? 1.0F : 0.0F, 0, 0, 0},
                         .image = image});
    }
    return Result<std::vector<ReflectionProbePreviewDraw>>::Ok(std::move(draws));
}
auto ReflectionProbePreviewPass::BindDraws(const render::OutputId& output,
                                           rhi::FrameResourceContext frame,
                                           std::span<ReflectionProbePreviewDraw> draws,
                                           std::optional<rhi::GpuRetirementToken> previous)
    -> Result<void> {
    if (draws.empty() && !bindings_.contains(output.value))
        return Result<void>::Ok();
    auto& slots = bindings_[output.value];
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& bindings = slots.at(frame.frameSlot);
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const bool created = i == bindings.size();
        if (created) {
            DUCT_TRY_ASSIGN(auto group, gpu_->AllocateBindGroup(
                                            {.layout = cubeLayout_,
                                             .scope = gpu_runtime::DescriptorScope::Global,
                                             .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                             .debugName = "reflection_probe_preview"}));
            bindings.push_back({.group = group});
        }
        auto& binding = bindings[i];
        const auto image = draws[i].image;
        if (created || image.texture != binding.image.texture ||
            image.sampler != binding.image.sampler) {
            const std::array writes{
                rhi::BindGroupWrite{.bindGroup = binding.group,
                                    .binding = 0,
                                    .type = rhi::BindingType::CombinedImageSampler,
                                    .image = image}};
            DUCT_TRY(gpu_->UpdateBindGroup(writes));
            binding.image = image;
        }
        draws[i].binding = binding.group;
    }
    while (bindings.size() > draws.size()) {
        if (bindings.back().group.IsValid()) {
            if (previous)
                DUCT_TRY(gpu_->RetireBindGroup(bindings.back().group, *previous));
            else
                DUCT_TRY(gpu_runtime::RetireAfterCompletedWork(*gpu_, bindings.back().group,
                                                               "unused_reflection_probe_preview"));
        }
        bindings.pop_back();
    }
    return Result<void>::Ok();
}
auto ReflectionProbePreviewPass::Record(rhi::CommandList& commands, rhi::BindGroupHandle frame,
                                        std::span<const ReflectionProbePreviewDraw> draws)
    -> Result<void> {
    if (draws.empty())
        return Result<void>::Ok();
    DUCT_TRY(commands.SetPipeline(pipeline_));
    DUCT_TRY(commands.SetBindGroup(0, layout_, frame));
    for (const auto& draw : draws) {
        const std::array push{draw.centerRadius, draw.bounds, draw.options};
        DUCT_TRY(commands.PushConstants(
            layout_, rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment, 0,
            std::as_bytes(std::span{push})));
        DUCT_TRY(commands.SetBindGroup(1, layout_, draw.binding));
        DUCT_TRY(commands.Draw(6));
    }
    return Result<void>::Ok();
}
auto ReflectionProbePreviewPass::RetireView(const render::OutputId& output,
                                            rhi::GpuRetirementToken token) -> Result<void> {
    const auto found = bindings_.find(output.value);
    if (found == bindings_.end())
        return Result<void>::Ok();
    if (!device_->IsDeviceLost())
        for (auto& slot : found->second)
            for (auto& binding : slot) {
                if (!binding.group.IsValid())
                    continue;
                DUCT_TRY(gpu_->RetireBindGroup(binding.group, token));
                binding.group.Reset();
            }
    bindings_.erase(found);
    return Result<void>::Ok();
}
} // namespace duct::render_pipeline_forward
