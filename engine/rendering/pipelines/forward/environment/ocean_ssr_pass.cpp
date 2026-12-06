#include "ocean_ssr_pass.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "ocean_pass.h"
#include <algorithm>
#include <bit>

namespace duct::render_pipeline_forward {
namespace fg = frame_graph;
using namespace rhi;
namespace {
constexpr auto kHdr = Format::R16G16B16A16_SFloat;
constexpr auto kQueue = fg::FrameQueueIntent::Graphics;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
auto Sample(BindGroupHandle group, unsigned binding, TextureHandle tex, SamplerHandle sampler)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::CombinedImageSampler,
            .image = {tex, sampler}};
}
auto Storage(BindGroupHandle group, unsigned binding, TextureHandle tex) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = tex}};
}
auto Uniform(BindGroupHandle group, unsigned binding, const OceanSSRDraw& draw) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::UniformBuffer,
            .buffer = {.buffer = draw.uniform, .range = draw.uniformBytes}};
}
auto DeclareRead(fg::Builder& graph, fg::ResourceHandle h, fg::FrameAccessStage stage = kCompute)
    -> Result<void> {
    if (h == fg::kInvalidResourceHandle)
        return Result<void>::Ok();
    return graph.Read(h, ResourceState::ShaderRead, stage, kQueue);
}
auto Dispatch(CommandList& cmd, const ForwardComputeProgram& p, BindGroupHandle group, unsigned w,
              unsigned h) -> Result<void> {
    DUCT_TRY(cmd.SetComputePipeline(p.pipeline));
    DUCT_TRY(cmd.SetComputeBindGroup(0, p.layout, group));
    return cmd.Dispatch((w + 7) / 8, (h + 7) / 8, 1);
}
} // namespace

auto OceanSSRSlot::Retire(gpu_runtime::Runtime& gpu, GpuRetirementToken token) -> Result<void> {
    DUCT_TRY(depthMips.Retire(gpu, token));
    DUCT_TRY(colorMips.Retire(gpu, token));
    for (auto* g : {&prepare[0], &prepare[1], &trace, &resolve}) {
        if (g->IsValid())
            DUCT_TRY(gpu.RetireBindGroup(*g, token));
        g->Reset();
    }
    return Result<void>::Ok();
}

auto OceanSSRPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                          const OceanSSRDraw& draw, bool split) -> Result<void> {
    auto& device = gpu.GetDevice();
    DUCT_TRY(color_.base.Ensure(device, shaders, "scene_renderer.ocean_ssr_color_pyramid"));
    DUCT_TRY(color_.reduce.Ensure(device, shaders, "scene_renderer.ocean_ssr_color_pyramid_mip"));
    DUCT_TRY(trace_.Ensure(device, shaders, "scene_renderer.ocean_ssr_trace"));
    DUCT_TRY(resolve_.Ensure(device, shaders, "scene_renderer.ocean_ssr_resolve"));
    if (!colorSampler_.IsValid()) {
        DUCT_TRY_ASSIGN(colorSampler_,
                        gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                            .magFilter = FilterMode::Linear,
                                            .mipFilter = FilterMode::Linear,
                                            .addressU = AddressMode::ClampToEdge,
                                            .addressV = AddressMode::ClampToEdge,
                                            .maxLod = 4,
                                            .debugName = "ocean_reflection_pyramid"}));
    }
    if (prepare_[split].IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(const auto ps,
                    shaders.FindVariantStage({.shader = {"scene_renderer.ocean_ssr_prepare"},
                                              .variant = split ? "split" : "default",
                                              .entryPoint = {"main"}},
                                             shader::Stage::Fragment, device.GetBackend()));
    if (!fragment_[split].IsValid()) {
        DUCT_TRY_ASSIGN(fragment_[split], LoadShaderModule(device, ps, "ocean_ssr_prepare"));
    }
    if (!prepareBindings_[split].IsValid()) {
        DUCT_TRY_ASSIGN(const auto vs,
                        shaders.FindVariantStage({.shader = {"scene_renderer.ocean_surface"},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Vertex, device.GetBackend()));
        auto reflection = vs.reflection;
        MergeShaderReflection(reflection, ps.reflection);
        const auto descriptor = shader::BuildPipelineLayoutDescriptor(reflection);
        DUCT_TRY_ASSIGN(const auto g, FindLayoutGroup(descriptor, "Ocean"));
        DUCT_TRY_ASSIGN(prepareBindings_[split],
                        CreateBindGroupLayout(device, *g, "ocean_ssr_prepare"));
    }
    if (!prepareLayout_[split].IsValid()) {
        const std::array layouts{draw.frameLayout, prepareBindings_[split]};
        DUCT_TRY_ASSIGN(prepareLayout_[split],
                        device.CreatePipelineLayout(
                            {.bindGroupLayouts = layouts, .debugName = "ocean_ssr_prepare"}));
    }
    const VertexAttributeDesc position{.format = VertexFormat::Float32x2,
                                       .semanticName = "POSITION"};
    const VertexBufferLayoutDesc grid{.stride = 8, .attributes = {&position, 1}};
    DUCT_TRY_ASSIGN(prepare_[split],
                    device.CreateGraphicsPipeline(
                        {.vertexShader = draw.vertex,
                         .fragmentShader = fragment_[split],
                         .pipelineLayout = prepareLayout_[split],
                         .colorAttachmentFormat = kHdr,
                         .vertexBuffers = {&grid, 1},
                         .depthStencil = {.depthTestEnable = true,
                                          .depthWriteEnable = true,
                                          .depthCompareOp = CompareOp::Less,
                                          .depthAttachmentFormat = Format::D32_SFloat},
                         .cullMode = CullMode::None,
                         .debugName = "ocean_ssr_prepare"}));
    return Result<void>::Ok();
}

auto OceanSSRPass::Append(fg::Builder& graph, gpu_runtime::Runtime& gpu,
                          const shader::Library& shaders, OceanSSRSlot& slot, OceanDrawBatch& batch,
                          const OceanSSRDraw& draw, unsigned w, unsigned h, std::string_view output)
    -> Result<void> {
    const bool split = batch.receivers.medium.IsValid();
    DUCT_TRY(Ensure(gpu, shaders, draw, split));
    auto& r = batch.receivers;
    const auto colorWidth = (w + 1) / 2, colorHeight = (h + 1) / 2;
    const auto suffix = "/" + std::string(output);
    const auto hiz = r.hiz;
    constexpr auto usage = TextureUsage::Sampled | TextureUsage::Storage;
    DUCT_TRY_ASSIGN(
        auto pyramid,
        color_.Append(graph, gpu, slot.colorMips,
                      {.width = colorWidth,
                       .height = colorHeight,
                       .mipLevels = std::min(5U, static_cast<unsigned>(std::bit_width(
                                                     std::max(colorWidth, colorHeight)))),
                       .usage = usage,
                       .format = kHdr,
                       .debugName = "OceanSSRColorPyramid"},
                      r.depth, r.color, draw.point, "ocean_ssr_color_pyramid" + suffix));
    DUCT_TRY_ASSIGN(auto geom,
                    graph.CreateTexture(
                        {.width = w,
                         .height = h,
                         .usage = TextureUsage::Sampled | TextureUsage::ColorAttachment,
                         .format = kHdr,
                         .optimizedClearValue = TextureOptimizedClearValue{.color = {0, 0, 0, 0}},
                         .debugName = "ocean_ssr_geom"}));
    DUCT_TRY_ASSIGN(
        auto depth,
        graph.CreateTexture({.width = w,
                             .height = h,
                             .usage = TextureUsage::Sampled | TextureUsage::DepthStencilAttachment,
                             .format = Format::D32_SFloat,
                             .optimizedClearValue = TextureOptimizedClearValue{.depth = 1},
                             .debugName = "ocean_ssr_depth"}));
    DUCT_TRY_ASSIGN(auto hit, graph.CreateTexture({.width = w,
                                                   .height = h,
                                                   .usage = usage,
                                                   .format = kHdr,
                                                   .debugName = "ocean_ssr_hit"}));
    DUCT_TRY_ASSIGN(auto resolved, graph.CreateTexture({.width = w,
                                                        .height = h,
                                                        .usage = usage,
                                                        .format = kHdr,
                                                        .debugName = "ocean_ssr_resolved"}));
    for (auto [group, layout] : {std::pair{&slot.prepare[split], prepareBindings_[split]},
                                 {&slot.trace, trace_.bindings},
                                 {&slot.resolve, resolve_.bindings}}) {
        if (!group->IsValid()) {
            DUCT_TRY_ASSIGN(
                *group, gpu.AllocateBindGroup({.layout = layout,
                                               .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                               .debugName = "ocean_ssr_view"}));
        }
    }
    auto prepare = slot.prepare[split], trace = slot.trace, resolve = slot.resolve;
    using enum fg::FrameAccessIntent;
    DUCT_TRY(graph.BeginPass(
        "ocean_ssr_prepare" + suffix, fg::PassType::Graphics,
        [=, this, &gpu](auto& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto d, ctx.ResolveTexture(batch.displacement, Read));
            DUCT_TRY_ASSIGN(auto slope, ctx.ResolveTexture(batch.slope, Read));
            DUCT_TRY_ASSIGN(auto j, ctx.ResolveTexture(batch.derivatives, Read));
            DUCT_TRY_ASSIGN(auto opaque, ctx.ResolveTexture(r.depth, Read));
            const std::array writes{BindGroupWrite{.bindGroup = prepare,
                                                   .binding = 0,
                                                   .type = BindingType::ReadOnlyStorageBuffer,
                                                   .buffer = {.buffer = draw.instances,
                                                              .range = draw.instanceBytes,
                                                              .stride = draw.instanceStride}},
                                    Sample(prepare, 1, d, draw.waves),
                                    Sample(prepare, 2, slope, draw.waves),
                                    Uniform(prepare, 5, draw),
                                    Sample(prepare, 7, j, draw.waves),
                                    Sample(prepare, 13, opaque, draw.point)};
            DUCT_TRY(gpu.UpdateBindGroup(writes));
            if (split) {
                DUCT_TRY_ASSIGN(auto c, ctx.ResolveTexture(r.boundary.coverage, Read));
                DUCT_TRY_ASSIGN(auto t, ctx.ResolveTexture(r.boundary.tag, Read));
                DUCT_TRY_ASSIGN(auto z, ctx.ResolveTexture(r.boundary.depth, Read));
                DUCT_TRY(gpu.UpdateBindGroup(std::array{Sample(prepare, 16, c, draw.point),
                                                        Sample(prepare, 17, t, draw.point),
                                                        Sample(prepare, 18, z, draw.point)}));
            }
            RenderingInfo info;
            info.renderWidth = w;
            info.renderHeight = h;
            info.transitionPolicy = RenderingTransitionPolicy::External;
            info.hasDepth = true;
            info.colorAttachment.target.kind = info.depthAttachment.target.kind =
                RenderingAttachmentTargetKind::Texture;
            DUCT_TRY_ASSIGN(info.colorAttachment.target.texture, ctx.ResolveTexture(geom, Write));
            DUCT_TRY_ASSIGN(info.depthAttachment.target.texture, ctx.ResolveTexture(depth, Write));
            info.colorAttachment.finalState = ResourceState::ColorAttachment;
            info.depthAttachment.finalState = ResourceState::DepthWrite;
            info.colorAttachment.format = kHdr;
            info.colorAttachment.clearColor = {0, 0, 0, 0};
            info.depthAttachment.format = Format::D32_SFloat;
            info.depthAttachment.storeOp = StoreOp::Store;
            auto& cmd = ctx.commandList;
            DUCT_TRY(cmd.BeginRendering(info));
            auto recorded = [&]() -> Result<void> {
                DUCT_TRY(cmd.SetViewport({0, 0, float(w), float(h), 0, 1}));
                DUCT_TRY(cmd.SetScissor({0, 0, w, h}));
                DUCT_TRY(cmd.SetPipeline(prepare_[split]));
                DUCT_TRY(cmd.SetBindGroup(0, prepareLayout_[split], draw.frame));
                DUCT_TRY(cmd.SetBindGroup(1, prepareLayout_[split], prepare));
                DUCT_TRY(cmd.SetVertexBuffer(draw.vertices));
                DUCT_TRY(cmd.SetIndexBuffer(draw.indices));
                return cmd.DrawIndexed(draw.indexCount, batch.count, 0, 0, 0);
            }();
            auto ended = cmd.EndRendering();
            if (recorded.IsErr() && ended.IsErr())
                return Result<void>::Err(
                    std::move(recorded).TakeError().WithRelated(std::move(ended).TakeError()));
            return recorded.IsErr() ? std::move(recorded) : std::move(ended);
        },
        {.displayName = "OceanSSRPrepare"}));
    DUCT_TRY(graph.SetColorAttachment(geom, LoadOp::Clear, StoreOp::Store));
    DUCT_TRY(graph.SetDepthAttachment(depth, LoadOp::Clear, StoreOp::Store));
    DUCT_TRY(graph.Read(batch.patches, ResourceState::ShaderRead,
                        fg::FrameAccessStage::VertexShader, kQueue));
    DUCT_TRY(graph.Read(batch.displacement, ResourceState::ShaderRead,
                        fg::FrameAccessStage::VertexShader, kQueue));
    if (split)
        for (auto input : {r.boundary.coverage, r.boundary.tag, r.boundary.depth})
            DUCT_TRY(DeclareRead(graph, input, fg::FrameAccessStage::FragmentShader));
    for (auto id : {r.depth, batch.derivatives, batch.slope})
        DUCT_TRY(graph.Read(id, ResourceState::ShaderRead, fg::FrameAccessStage::FragmentShader,
                            kQueue));
    auto bindScene = [=](auto& ctx,
                         BindGroupHandle group) -> Result<std::array<BindGroupWrite, 4>> {
        DUCT_TRY_ASSIGN(auto z, ctx.ResolveTexture(depth, Read));
        DUCT_TRY_ASSIGN(auto solid, ctx.ResolveTexture(r.depth, Read));
        auto n = draw.normalFallback;
        if (r.normal != fg::kInvalidResourceHandle) {
            DUCT_TRY_ASSIGN(n, ctx.ResolveTexture(r.normal, Read));
        }
        return Result<std::array<BindGroupWrite, 4>>::Ok(
            {Uniform(group, 0, draw), Sample(group, 1, z, draw.point),
             Sample(group, 2, solid, draw.point), Sample(group, 3, n, draw.point)});
    };
    DUCT_TRY(graph.BeginPass(
        "ocean_ssr_trace" + suffix, fg::PassType::Compute,
        [=, this, &gpu](auto& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto scene, bindScene(ctx, trace));
            DUCT_TRY(gpu.UpdateBindGroup(scene));
            DUCT_TRY_ASSIGN(auto g, ctx.ResolveTexture(geom, Read));
            DUCT_TRY_ASSIGN(auto pyramidZ, ctx.ResolveTexture(hiz, Read));
            DUCT_TRY_ASSIGN(auto disp, ctx.ResolveTexture(batch.displacement, Read));
            DUCT_TRY_ASSIGN(auto result, ctx.ResolveTexture(hit, Write));
            DUCT_TRY(gpu.UpdateBindGroup(
                std::array{Sample(trace, 4, g, draw.point), Sample(trace, 5, pyramidZ, draw.point),
                           Sample(trace, 6, disp, draw.waves), Storage(trace, 7, result)}));
            return Dispatch(ctx.commandList, trace_, trace, w, h);
        },
        {.displayName = "OceanSSRTrace", .preferredQueue = GpuQueueClass::Graphics}));
    for (auto id :
         {depth, r.depth, r.normal != fg::kInvalidResourceHandle ? r.normal : batch.detail, geom,
          hiz, batch.displacement})
        DUCT_TRY(DeclareRead(graph, id));
    DUCT_TRY(graph.Write(hit, ResourceState::ShaderWrite, kCompute, kQueue, true));
    DUCT_TRY(graph.BeginPass(
        "ocean_ssr_resolve" + suffix, fg::PassType::Compute,
        [=, this, &gpu](auto& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto scene, bindScene(ctx, resolve));
            DUCT_TRY(gpu.UpdateBindGroup(scene));
            DUCT_TRY_ASSIGN(auto g, ctx.ResolveTexture(geom, Read));
            DUCT_TRY_ASSIGN(auto hits, ctx.ResolveTexture(hit, Read));
            DUCT_TRY_ASSIGN(auto hdr, ctx.ResolveTexture(r.color, Read));
            DUCT_TRY_ASSIGN(auto mips, ctx.ResolveTexture(pyramid, Read));
            DUCT_TRY_ASSIGN(auto slope, ctx.ResolveTexture(batch.capillarySlope, Read));
            DUCT_TRY_ASSIGN(auto moment, ctx.ResolveTexture(batch.capillaryMoments, Read));
            DUCT_TRY_ASSIGN(auto result, ctx.ResolveTexture(resolved, Write));
            DUCT_TRY(gpu.UpdateBindGroup(std::array{
                Sample(resolve, 4, g, draw.point), Sample(resolve, 5, hits, draw.point),
                Sample(resolve, 6, hdr, draw.point), Sample(resolve, 7, mips, colorSampler_),
                Sample(resolve, 8, slope, draw.waves), Sample(resolve, 9, moment, draw.waves),
                Storage(resolve, 10, result)}));
            return Dispatch(ctx.commandList, resolve_, resolve, w, h);
        },
        {.displayName = "OceanSSRResolve", .preferredQueue = GpuQueueClass::Graphics}));
    for (auto id :
         {depth, r.depth, r.normal != fg::kInvalidResourceHandle ? r.normal : batch.detail, hit,
          r.color, pyramid, geom, batch.capillarySlope, batch.capillaryMoments})
        DUCT_TRY(DeclareRead(graph, id));
    DUCT_TRY(graph.Write(resolved, ResourceState::ShaderWrite, kCompute, kQueue, true));
    r.ssrResolved = resolved;
    return Result<void>::Ok();
}

auto OceanSSRPass::Destroy(gpu_runtime::Runtime& gpu, GpuRetirementToken token) -> Result<void> {
    auto& device = gpu.GetDevice();
    if (colorSampler_.IsValid()) {
        DUCT_TRY(gpu.ReleaseSampler(colorSampler_, token));
        colorSampler_.Reset();
    }
    color_.Destroy(device);
    trace_.Destroy(device);
    resolve_.Destroy(device);
    for (unsigned split = 0; split < 2; ++split) {
        if (prepare_[split].IsValid())
            device.DestroyGraphicsPipeline(prepare_[split]);
        if (prepareLayout_[split].IsValid())
            device.DestroyPipelineLayout(prepareLayout_[split]);
        if (prepareBindings_[split].IsValid())
            device.DestroyBindGroupLayout(prepareBindings_[split]);
        if (fragment_[split].IsValid())
            device.DestroyShaderModule(fragment_[split]);
        prepare_[split].Reset();
        prepareLayout_[split].Reset();
        prepareBindings_[split].Reset();
        fragment_[split].Reset();
    }
    return Result<void>::Ok();
}
} // namespace duct::render_pipeline_forward
