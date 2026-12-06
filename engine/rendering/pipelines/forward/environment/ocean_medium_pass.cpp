#include "ocean_medium_pass.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "ocean_pass.h"
namespace duct::render_pipeline_forward {
using namespace rhi;
auto OceanMediumPass::Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                              std::array<BindGroupLayoutHandle, 3> layouts, ShaderHandle vertex,
                              Format hdr, Format depth, BindGroupHandle& group) -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!pipeline_.IsValid()) {
        DUCT_TRY_ASSIGN(const auto ps,
                        shaders.FindVariantStage({.shader = {"scene_renderer.ocean_medium"},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Fragment, device.GetBackend()));
        if (!fragment_.IsValid()) {
            DUCT_TRY_ASSIGN(fragment_, LoadShaderModule(device, ps, "ocean_medium"));
        }
        if (!bindings_.IsValid()) {
            const auto desc = shader::BuildPipelineLayoutDescriptor(ps.reflection);
            DUCT_TRY_ASSIGN(auto g, FindLayoutGroup(desc, "OceanBoundary"));
            DUCT_TRY_ASSIGN(bindings_, CreateBindGroupLayout(device, *g, "ocean_medium"));
        }
        if (!layout_.IsValid()) {
            const std::array groups{layouts[0], layouts[1], layouts[2], bindings_};
            DUCT_TRY_ASSIGN(layout_, device.CreatePipelineLayout({.bindGroupLayouts = groups,
                                                                  .debugName = "ocean_medium"}));
        }
        DUCT_TRY_ASSIGN(pipeline_, device.CreateGraphicsPipeline(
                                       {.vertexShader = vertex,
                                        .fragmentShader = fragment_,
                                        .pipelineLayout = layout_,
                                        .colorAttachmentFormat = hdr,
                                        .depthStencil = {.depthAttachmentFormat = depth},
                                        .colorBlend = ColorBlendState::AlphaBlend(),
                                        .cullMode = CullMode::None,
                                        .debugName = "ocean_medium"}));
    }
    if (!group.IsValid()) {
        DUCT_TRY_ASSIGN(group,
                        gpu.AllocateBindGroup({.layout = bindings_,
                                               .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                               .debugName = "ocean_medium"}));
    }
    return Result<void>::Ok();
}
auto OceanMediumPass::Bind(gpu_runtime::Runtime& gpu, const frame_graph::Physicalization& images,
                           const OceanReceiverFrame& frame, SamplerHandle point) -> Result<void> {
    auto b = frame.boundary;
    auto ids = std::array{b.coverage == frame_graph::kInvalidResourceHandle ? b.tag : b.coverage,
                          b.tag, b.depth, frame.hiz};
    std::array<BindGroupWrite, 4> writes{};
    for (unsigned i = 0; i < writes.size(); ++i) {
        auto it = images.textureHandles.find(ids[i]);
        if (it == images.textureHandles.end() || !it->second.IsValid())
            return Result<void>::Err(ErrorCode::InvalidState, "Ocean medium input not physicalized",
                                     ErrorSubsystem::Rendering);
        writes[i] = {.bindGroup = frame.medium,
                     .binding = i,
                     .type = BindingType::CombinedImageSampler,
                     .image = {it->second, point}};
    }
    return gpu.UpdateBindGroup(writes);
}
auto OceanMediumPass::Record(CommandList& c, BindGroupHandle frame, BindGroupHandle water,
                             BindGroupHandle environment, BindGroupHandle boundary) const
    -> Result<void> {
    DUCT_TRY(c.SetPipeline(pipeline_));
    const std::array groups{frame, water, environment, boundary};
    for (unsigned i = 0; i < groups.size(); ++i)
        DUCT_TRY(c.SetBindGroup(i, layout_, groups[i]));
    return c.Draw(3);
}
void OceanMediumPass::Destroy(Device& d) {
    if (classPipeline_.IsValid())
        d.DestroyGraphicsPipeline(classPipeline_);
    if (classShader_.IsValid())
        d.DestroyShaderModule(classShader_);
    if (pipeline_.IsValid())
        d.DestroyGraphicsPipeline(pipeline_);
    if (layout_.IsValid())
        d.DestroyPipelineLayout(layout_);
    if (bindings_.IsValid())
        d.DestroyBindGroupLayout(bindings_);
    if (fragment_.IsValid())
        d.DestroyShaderModule(fragment_);
    *this = {};
}
auto OceanMediumPass::RetireHistory(gpu_runtime::Runtime& gpu, std::string_view output,
                                    GpuRetirementToken token) -> Result<void> {
    auto found = history_.find(output);
    if (found != history_.end()) {
        for (auto& p : found->second.pages)
            if (p.image.IsValid()) {
                DUCT_TRY(gpu.RetireTexture(p.image, token));
                p = {};
            }
        history_.erase(found);
    }
    return Result<void>::Ok();
}
void OceanMediumPass::EndFrame(bool submitted) {
    for (auto& [_, h] : history_) {
        if (submitted && h.pending.has_value()) {
            h.valid = *h.pending;
            if (h.valid) {
                h.read ^= 1;
                h.key = h.nextKey;
                h.pages[h.read].produced = h.serial;
            }
        }
        h.pending.reset();
    }
}
auto OceanMediumPass::AppendHistory(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                    ShaderHandle vertex, frame_graph::Builder& graph,
                                    const render::OutputId& output, render::Extent2D extent,
                                    const render::ExposureHistoryContext& camera,
                                    render::FrameSerial serial, const OceanDrawBatch* water,
                                    const BindGroupHandle& frame, const BindGroupHandle& env)
    -> Result<postprocess::TaaBoundary> {
    namespace fg = frame_graph;
    postprocess::TaaBoundary result;
    auto& device = gpu.GetDevice();
    auto it = history_.find(output.value);
    if (!water && it == history_.end())
        return Result<postprocess::TaaBoundary>::Ok(result);
    auto& h = history_[output.value];
    const auto& old = h.pages[h.read];
    auto& next = h.pages[h.read ^ 1];
    auto retireToken = [&]() -> Result<GpuRetirementToken> {
        auto t = device.LastSubmittedRetirementToken();
        if (t.IsValid())
            return Result<GpuRetirementToken>::Ok(t);
        return device.IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                    "ocean_medium_history");
    };
    if (!water && !h.valid) {
        DUCT_TRY_ASSIGN(auto t, retireToken());
        DUCT_TRY(RetireHistory(gpu, output.value, t));
        return Result<postprocess::TaaBoundary>::Ok(result);
    }
    constexpr auto usage = TextureUsage::ColorAttachment | TextureUsage::Sampled;
    auto import = [&](const Page& page) {
        return graph.ImportHistoryTexture(
            "OceanMediumHistory", page.image,
            {.width = extent.width,
             .height = extent.height,
             .usage = usage,
             .format = Format::R8_UNorm,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = ShaderStageMask::Compute,
             .finalShaderReadStages = ShaderStageMask::Compute},
            {.initialized = page.produced.value != 0,
             .initialState = page.produced.value ? ResourceState::ShaderRead
                                                 : (device.GetBackend() == Backend::D3D12
                                                        ? ResourceState::Common
                                                        : ResourceState::Undefined),
             .lastProducedFrameSerial = page.produced.value});
    };
    if (camera.cameraCut || h.key != camera.key || old.extent.width != extent.width ||
        old.extent.height != extent.height)
        h.valid = false;
    if (h.valid)
        result.previous = import(old);
    h.pending = water != nullptr;
    h.nextKey = camera.key;
    h.serial = serial;
    if (!water)
        return Result<postprocess::TaaBoundary>::Ok(result);
    if (next.image.IsValid() &&
        (next.extent.width != extent.width || next.extent.height != extent.height)) {
        DUCT_TRY_ASSIGN(auto t, retireToken());
        DUCT_TRY(gpu.RetireTexture(next.image, t));
        next = {};
    }
    if (!next.image.IsValid()) {
        DUCT_TRY_ASSIGN(next.image, gpu.CreateTexture({.width = extent.width,
                                                       .height = extent.height,
                                                       .format = Format::R8_UNorm,
                                                       .usage = usage,
                                                       .debugName = "ocean_medium_history"}));
        next.extent = extent;
    }
    if (!classPipeline_.IsValid()) {
        if (!classShader_.IsValid()) {
            DUCT_TRY_ASSIGN(auto ps,
                            shaders.FindVariantStage({.shader = {"scene_renderer.ocean_medium"},
                                                      .variant = "boundary_class",
                                                      .entryPoint = {"main"}},
                                                     shader::Stage::Fragment, device.GetBackend()));
            DUCT_TRY_ASSIGN(classShader_, LoadShaderModule(device, ps, "ocean_medium_class"));
        }
        DUCT_TRY_ASSIGN(classPipeline_,
                        device.CreateGraphicsPipeline({.vertexShader = vertex,
                                                       .fragmentShader = classShader_,
                                                       .pipelineLayout = layout_,
                                                       .colorAttachmentFormat = Format::R8_UNorm,
                                                       .debugName = "ocean_medium_class"}));
    }
    result.current = import(next);
    auto target = result.current;
    auto surface = water->group, boundary = water->receivers.medium;
    DUCT_TRY(graph.BeginPass(
        "ocean_medium_class/" + output.value, fg::PassType::Graphics,
        [=, this, &frame, &env](auto& ctx) -> Result<void> {
            RenderingInfo info;
            info.renderWidth = extent.width;
            info.renderHeight = extent.height;
            info.transitionPolicy = RenderingTransitionPolicy::External;
            info.colorAttachment.target.kind = RenderingAttachmentTargetKind::Texture;
            DUCT_TRY_ASSIGN(info.colorAttachment.target.texture,
                            ctx.ResolveTexture(target, fg::FrameAccessIntent::Write));
            info.colorAttachment.loadOp = LoadOp::DontCare;
            info.colorAttachment.format = Format::R8_UNorm;
            info.colorAttachment.finalState = ResourceState::ColorAttachment;
            auto& c = ctx.commandList;
            DUCT_TRY(c.BeginRendering(info));
            auto draw = [&]() -> Result<void> {
                DUCT_TRY(c.SetViewport({0, 0, float(extent.width), float(extent.height), 0, 1}));
                DUCT_TRY(c.SetScissor({0, 0, extent.width, extent.height}));
                DUCT_TRY(c.SetPipeline(classPipeline_));
                const std::array groups{frame, surface, env, boundary};
                for (unsigned i = 0; i < groups.size(); ++i)
                    DUCT_TRY(c.SetBindGroup(i, layout_, groups[i]));
                return c.Draw(3);
            }();
            auto end = c.EndRendering();
            if (draw.IsErr() && end.IsErr())
                return Result<void>::Err(
                    std::move(draw).TakeError().WithRelated(std::move(end).TakeError()));
            return draw.IsErr() ? std::move(draw) : std::move(end);
        },
        {.displayName = "Ocean medium history"}));
    // Keep all descriptors in the shared water set readable until this later draw (D3D12 static
    // SRVs).
    const auto& r = water->receivers;
    for (auto id : {water->displacement, water->slope, water->derivatives, water->foam,
                    water->detail, water->capillarySlope, water->capillaryMoments, water->macroSun,
                    water->macroSky, r.depth, r.normal, r.color, r.ssrResolved, r.boundary.coverage,
                    r.boundary.tag, r.boundary.depth, r.hiz})
        if (id != fg::kInvalidResourceHandle)
            DUCT_TRY(graph.Read(id, ResourceState::ShaderRead, fg::FrameAccessStage::FragmentShader,
                                fg::FrameQueueIntent::Graphics));
    DUCT_TRY(graph.SetColorAttachment(target, LoadOp::DontCare, StoreOp::Store));
    return Result<postprocess::TaaBoundary>::Ok(result);
}
} // namespace duct::render_pipeline_forward
