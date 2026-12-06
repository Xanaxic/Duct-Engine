#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "ocean_pass.h"
#include "ocean_view_boundary.h"

namespace duct::render_pipeline_forward {
using namespace rhi;
namespace fg = frame_graph;
namespace {
constexpr auto queue = fg::FrameQueueIntent::Graphics;
constexpr auto compute = fg::FrameAccessStage::ComputeShader;
auto Uniform(BindGroupHandle group, unsigned i, BufferHandle buffer, std::uint64_t bytes)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = i,
            .type = BindingType::UniformBuffer,
            .buffer = {.buffer = buffer, .range = bytes}};
}
auto Storage(BindGroupHandle group, unsigned i, TextureHandle t,
             StorageTextureAccess access = StorageTextureAccess::Write) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = i,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = t, .access = access}};
}
auto Sample(BindGroupHandle group, unsigned i, TextureHandle t, SamplerHandle sampler)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = i,
            .type = BindingType::CombinedImageSampler,
            .image = {t, sampler}};
}
auto EnsureGroup(gpu_runtime::Runtime& gpu, BindGroupHandle& g, BindGroupLayoutHandle layout)
    -> Result<void> {
    if (!g.IsValid()) {
        DUCT_TRY_ASSIGN(g,
                        gpu.AllocateBindGroup({.layout = layout,
                                               .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                               .debugName = "ocean_boundary"}));
    }
    return Result<void>::Ok();
}
auto WriteUniform(gpu_runtime::Runtime& gpu, BufferHandle& b, const auto& data)
    -> Result<std::uint64_t> {
    const auto size = AlignUniformBindingRange(gpu.GetDevice(), sizeof(data));
    if (!b.IsValid()) {
        DUCT_TRY_ASSIGN(b, gpu.CreateBuffer({.size = size,
                                             .usage = BufferUsage::Uniform,
                                             .memoryUsage = MemoryUsage::CpuToGpu,
                                             .debugName = "ocean_boundary_constants"}));
    }
    DUCT_TRY(gpu.GetDevice().WriteBuffer(b, 0, std::as_bytes(std::span{&data, 1})));
    return Result<std::uint64_t>::Ok(size);
}
} // namespace
auto OceanBoundarySlot::Retire(gpu_runtime::Runtime& gpu, GpuRetirementToken token)
    -> Result<void> {
    for (auto* g : {&triangles, &coverage, &tag, &display}) {
        if (g->IsValid())
            DUCT_TRY(gpu.RetireBindGroup(*g, token));
        g->Reset();
    }
    for (auto* b : {&nearUniform, &displayUniform}) {
        if (b->IsValid())
            DUCT_TRY(gpu.RetireBuffer(*b, token));
        b->Reset();
    }
    return Result<void>::Ok();
}
auto OceanViewBoundary::AppendNearWaterline(fg::Builder& graph, gpu_runtime::Runtime& gpu,
                                            const shader::Library& shaders, OceanBoundarySlot& slot,
                                            OceanDrawBatch& batch,
                                            const PreparedOceanView& prepared,
                                            const OceanBoundaryDraw& draw, std::string_view output)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    auto& frame = batch.receivers.boundary;
    const auto w = draw.width, h = draw.height;
    const auto suffix = "/" + std::string(output);
    using enum fg::FrameAccessIntent;

    DUCT_TRY(triangles_.Ensure(device, shaders, "scene_renderer.ocean_boundary_triangles"));
    DUCT_TRY(coverage_.Ensure(device, shaders, "scene_renderer.ocean_near_waterline"));
    DUCT_TRY(EnsureGroup(gpu, slot.triangles, triangles_.bindings));
    DUCT_TRY(EnsureGroup(gpu, slot.coverage, coverage_.bindings));
    const auto n = prepared.nearPatchCount;
    const auto& plane = prepared.nearPlane;
    const std::array constants{
        math::float4{draw.eye.x, draw.eye.y, draw.eye.z, float(n)},
        math::float4{plane.minXZ.x, plane.minXZ.y, plane.maxXZ.x, plane.maxXZ.y},
        math::float4{prepared.bounds.certifiedHeightBound, 0, 0, 0}};
    DUCT_TRY_ASSIGN(const auto size, WriteUniform(gpu, slot.nearUniform, constants));
    DUCT_TRY_ASSIGN(auto scratch, graph.CreateTexture({.width = 1537,
                                                       .height = std::max(1U, n),
                                                       .usage = TextureUsage::Storage,
                                                       .format = Format::R32G32B32A32_SFloat,
                                                       .debugName = "ocean_near_triangles"}));
    DUCT_TRY_ASSIGN(frame.coverage,
                    graph.CreateTexture({.width = w,
                                         .height = h,
                                         .usage = TextureUsage::Sampled | TextureUsage::Storage |
                                                  TextureUsage::TransferSrc,
                                         .format = Format::R8_UNorm,
                                         .debugName = "ocean_near_coverage"}));
    const auto mesh = slot.triangles, classify = slot.coverage;
    const auto near = slot.nearUniform;
    const auto coverage = frame.coverage, displacement = batch.displacement;
    DUCT_TRY(graph.BeginPass(
        "ocean_near_waterline" + suffix, fg::PassType::Compute,
        [=, this, &gpu](auto& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto d, ctx.ResolveTexture(displacement, Read));
            DUCT_TRY_ASSIGN(auto bins, ctx.ResolveTexture(scratch, Write));
            DUCT_TRY_ASSIGN(auto target, ctx.ResolveTexture(coverage, Write));
            BindGroupWrite patches{.bindGroup = mesh,
                                   .binding = 3,
                                   .type = BindingType::ReadOnlyStorageBuffer,
                                   .buffer = {.buffer = draw.instances,
                                              .range = draw.instanceBytes,
                                              .stride = sizeof(OceanPatchInstance)}};
            DUCT_TRY(gpu.UpdateBindGroup(std::array{
                Uniform(mesh, 0, draw.uniform, draw.uniformBytes), Sample(mesh, 1, d, draw.waves),
                Uniform(mesh, 2, near, size), patches, Storage(mesh, 4, bins),
                Uniform(classify, 0, draw.uniform, draw.uniformBytes),
                Sample(classify, 1, d, draw.waves), Uniform(classify, 2, near, size),
                Storage(classify, 3, bins, StorageTextureAccess::ReadWrite),
                Storage(classify, 4, target)}));
            auto& cmd = ctx.commandList;
            DUCT_TRY(cmd.SetComputePipeline(triangles_.pipeline));
            DUCT_TRY(cmd.SetComputeBindGroup(0, triangles_.layout, mesh));
            DUCT_TRY(cmd.Dispatch(std::max(n, 1U), 1, 1));
            const ResourceBarrierDesc barrier{
                .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = bins},
                .before = ResourceState::ShaderWrite,
                .after = ResourceState::ShaderWrite};
            DUCT_TRY(cmd.TransitionResources({&barrier, 1}));
            DUCT_TRY(cmd.SetComputePipeline(coverage_.pipeline));
            DUCT_TRY(cmd.SetComputeBindGroup(0, coverage_.layout, classify));
            return cmd.Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        },
        {.hasSideEffects = true,
         .displayName = "OceanNearWaterline",
         .preferredQueue = GpuQueueClass::Graphics}));
    DUCT_TRY(graph.Read(batch.displacement, ResourceState::ShaderRead, compute, queue));
    if (n)
        DUCT_TRY(graph.Read(batch.patches, ResourceState::ShaderRead, compute, queue));
    DUCT_TRY(graph.Write(scratch, ResourceState::ShaderWrite, compute, queue, true));
    DUCT_TRY(graph.Write(frame.coverage, ResourceState::ShaderWrite, compute, queue, true));

    return Result<void>::Ok();
}
auto OceanViewBoundary::Append(fg::Builder& graph, gpu_runtime::Runtime& gpu,
                               const shader::Library& shaders, OceanBoundarySlot& slot,
                               OceanDrawBatch& batch, const PreparedOceanView& prepared,
                               const OceanBoundaryDraw& draw, std::string_view output)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    const auto w = draw.width, h = draw.height;
    const bool mixed = prepared.nearPlane.medium == OceanViewSubmersion::Mixed;
    auto& frame = batch.receivers.boundary;
    const auto suffix = "/" + std::string(output);
    auto fragment = [&](const char* name) {
        return shaders.FindVariantStage(
            {.shader = {name}, .variant = "default", .entryPoint = {"main"}},
            shader::Stage::Fragment, device.GetBackend());
    };
    using enum fg::FrameAccessIntent;
    if (mixed)
        DUCT_TRY(AppendNearWaterline(graph, gpu, shaders, slot, batch, prepared, draw, output));
    if (!tagFragment_.IsValid()) {
        DUCT_TRY_ASSIGN(const auto ps, fragment("scene_renderer.ocean_first_interface"));
        DUCT_TRY_ASSIGN(tagFragment_, LoadShaderModule(device, ps, "ocean_first_interface"));
    }
    if (!tagPipeline_.IsValid()) {
        if (!tagBindings_.IsValid()) {
            DUCT_TRY_ASSIGN(auto vs,
                            shaders.FindVariantStage({.shader = {"scene_renderer.ocean_surface"},
                                                      .variant = "default",
                                                      .entryPoint = {"main"}},
                                                     shader::Stage::Vertex, device.GetBackend()));
            const auto desc = shader::BuildPipelineLayoutDescriptor(vs.reflection);
            DUCT_TRY_ASSIGN(auto layout, FindLayoutGroup(desc, "Ocean"));
            DUCT_TRY_ASSIGN(tagBindings_,
                            CreateBindGroupLayout(device, *layout, "ocean_interface_vertices"));
        }
        if (!tagLayout_.IsValid()) {
            const std::array groups{draw.frameLayout, tagBindings_};
            DUCT_TRY_ASSIGN(tagLayout_,
                            device.CreatePipelineLayout({.bindGroupLayouts = groups,
                                                         .debugName = "ocean_first_interface"}));
        }
        const VertexAttributeDesc pos{.format = VertexFormat::Float32x2,
                                      .semanticName = "POSITION"};
        const VertexBufferLayoutDesc grid{.stride = 8, .attributes = {&pos, 1}};
        DUCT_TRY_ASSIGN(tagPipeline_,
                        device.CreateGraphicsPipeline(
                            {.vertexShader = draw.vertex,
                             .fragmentShader = tagFragment_,
                             .pipelineLayout = tagLayout_,
                             .colorAttachmentFormat = Format::R8_UNorm,
                             .vertexBuffers = {&grid, 1},
                             .depthStencil = {.depthTestEnable = true,
                                              .depthWriteEnable = true,
                                              .depthCompareOp = CompareOp::Less,
                                              .depthAttachmentFormat = Format::D32_SFloat},
                             .cullMode = CullMode::None,
                             .debugName = "ocean_first_interface"}));
    }
    DUCT_TRY_ASSIGN(frame.tag,
                    graph.CreateTexture(
                        {.width = w,
                         .height = h,
                         .usage = TextureUsage::Sampled | TextureUsage::ColorAttachment |
                                  TextureUsage::TransferSrc,
                         .format = Format::R8_UNorm,
                         .optimizedClearValue = TextureOptimizedClearValue{.color = {0, 0, 0, 0}},
                         .debugName = "ocean_interface_tag"}));
    DUCT_TRY_ASSIGN(
        frame.depth,
        graph.CreateTexture({.width = w,
                             .height = h,
                             .usage = TextureUsage::Sampled | TextureUsage::DepthStencilAttachment |
                                      TextureUsage::TransferSrc,
                             .format = Format::D32_SFloat,
                             .optimizedClearValue = TextureOptimizedClearValue{.depth = 1},
                             .debugName = "ocean_interface_depth"}));
    const auto tag = frame.tag, depth = frame.depth;
    DUCT_TRY(EnsureGroup(gpu, slot.tag, tagBindings_));
    const auto surface = slot.tag;
    const auto displacementHandle = batch.displacement;
    const auto count = batch.count;
    DUCT_TRY(graph.BeginPass(
        "ocean_first_interface" + suffix, fg::PassType::Graphics,
        [=, this, &gpu](auto& ctx) -> Result<void> {
            if (count) {
                DUCT_TRY_ASSIGN(auto d, ctx.ResolveTexture(displacementHandle, Read));
                DUCT_TRY(gpu.UpdateBindGroup(
                    std::array{BindGroupWrite{.bindGroup = surface,
                                              .binding = 0,
                                              .type = BindingType::ReadOnlyStorageBuffer,
                                              .buffer = {.buffer = draw.instances,
                                                         .range = draw.instanceBytes,
                                                         .stride = sizeof(OceanPatchInstance)}},
                               Sample(surface, 1, d, draw.waves),
                               Uniform(surface, 5, draw.uniform, draw.uniformBytes)}));
            }
            RenderingInfo info;
            info.hasDepth = true;
            info.renderWidth = w;
            info.renderHeight = h;
            info.transitionPolicy = RenderingTransitionPolicy::External;
            info.colorAttachment.target.kind = info.depthAttachment.target.kind =
                RenderingAttachmentTargetKind::Texture;
            DUCT_TRY_ASSIGN(info.colorAttachment.target.texture, ctx.ResolveTexture(tag, Write));
            DUCT_TRY_ASSIGN(info.depthAttachment.target.texture, ctx.ResolveTexture(depth, Write));
            info.colorAttachment.format = Format::R8_UNorm;
            info.depthAttachment.format = Format::D32_SFloat;
            info.colorAttachment.finalState = ResourceState::ColorAttachment;
            info.colorAttachment.clearColor = {0, 0, 0, 0};
            info.depthAttachment.storeOp = StoreOp::Store;
            auto& cmd = ctx.commandList;
            DUCT_TRY(cmd.BeginRendering(info));
            auto result = [&]() -> Result<void> {
                if (!count)
                    return Result<void>::Ok();
                DUCT_TRY(cmd.SetViewport({0, 0, float(w), float(h), 0, 1}));
                DUCT_TRY(cmd.SetScissor({0, 0, w, h}));
                DUCT_TRY(cmd.SetPipeline(tagPipeline_));
                DUCT_TRY(cmd.SetBindGroup(0, tagLayout_, *draw.frame));
                DUCT_TRY(cmd.SetBindGroup(1, tagLayout_, surface));
                DUCT_TRY(cmd.SetVertexBuffer(draw.vertices));
                DUCT_TRY(cmd.SetIndexBuffer(draw.indices));
                return cmd.DrawIndexed(draw.indexCount, count, 0, 0, 0);
            }();
            auto ended = cmd.EndRendering();
            if (result.IsErr() && ended.IsErr())
                return Result<void>::Err(
                    std::move(result).TakeError().WithRelated(std::move(ended).TakeError()));
            return result.IsErr() ? std::move(result) : std::move(ended);
        },
        {.hasSideEffects = true, .displayName = "OceanFirstInterface"}));
    DUCT_TRY(graph.SetColorAttachment(tag, LoadOp::Clear, StoreOp::Store));
    DUCT_TRY(graph.SetDepthAttachment(depth, LoadOp::Clear, StoreOp::Store));
    if (count) {
        DUCT_TRY(graph.Read(batch.patches, ResourceState::ShaderRead,
                            fg::FrameAccessStage::VertexShader, queue));
        DUCT_TRY(graph.Read(batch.displacement, ResourceState::ShaderRead,
                            fg::FrameAccessStage::VertexShader, queue));
    }
    if (draw.debug != scene::OceanDebugView::WaterlineCoverage &&
        draw.debug != scene::OceanDebugView::MediumTopology)
        return Result<void>::Ok();
    if (!displayPipeline_.IsValid()) {
        DUCT_TRY_ASSIGN(const auto ps, fragment("scene_renderer.ocean_boundary_debug"));
        if (!displayBindings_.IsValid()) {
            const auto desc = shader::BuildPipelineLayoutDescriptor(ps.reflection);
            DUCT_TRY_ASSIGN(const auto layout, FindLayoutGroup(desc, "PostprocessInput"));
            DUCT_TRY_ASSIGN(displayBindings_,
                            CreateBindGroupLayout(device, *layout, "ocean_boundary_debug"));
        }
        if (!displayLayout_.IsValid()) {
            DUCT_TRY_ASSIGN(displayLayout_,
                            device.CreatePipelineLayout({.bindGroupLayouts = {&displayBindings_, 1},
                                                         .debugName = "ocean_boundary_debug"}));
        }
        if (!displayFragment_.IsValid()) {
            DUCT_TRY_ASSIGN(displayFragment_, LoadShaderModule(device, ps, "ocean_boundary_debug"));
        }
        DUCT_TRY_ASSIGN(displayPipeline_,
                        device.CreateGraphicsPipeline(
                            {.vertexShader = draw.screenVertex,
                             .fragmentShader = displayFragment_,
                             .pipelineLayout = displayLayout_,
                             .colorAttachmentFormat = draw.format,
                             .depthStencil = {.depthTestEnable = false,
                                              .depthWriteEnable = false,
                                              .depthAttachmentFormat = draw.depthFormat},
                             .cullMode = CullMode::None,
                             .debugName = "ocean_boundary_debug"}));
    }
    DUCT_TRY(EnsureGroup(gpu, slot.display, displayBindings_));
    const math::float4 mode{mixed ? -1.F : 1.F, float(draw.debug), 0, 0};
    DUCT_TRY_ASSIGN(const auto size, WriteUniform(gpu, slot.displayUniform, mode));
    const auto write = Uniform(slot.display, 0, slot.displayUniform, size);
    DUCT_TRY(gpu.UpdateBindGroup({&write, 1}));
    frame.display = slot.display;
    return Result<void>::Ok();
}
auto OceanViewBoundary::RecordDebug(CommandList& cmd, BindGroupHandle display) const
    -> Result<void> {
    DUCT_TRY(cmd.SetPipeline(displayPipeline_));
    DUCT_TRY(cmd.SetBindGroup(0, displayLayout_, display));
    return cmd.Draw(3);
}
void OceanViewBoundary::Destroy(Device& device) noexcept {
    triangles_.Destroy(device);
    coverage_.Destroy(device);
    for (auto p : {tagPipeline_, displayPipeline_})
        if (p.IsValid())
            device.DestroyGraphicsPipeline(p);
    if (tagLayout_.IsValid())
        device.DestroyPipelineLayout(tagLayout_);
    if (tagBindings_.IsValid())
        device.DestroyBindGroupLayout(tagBindings_);
    if (displayLayout_.IsValid())
        device.DestroyPipelineLayout(displayLayout_);
    if (displayBindings_.IsValid())
        device.DestroyBindGroupLayout(displayBindings_);
    for (auto s : {tagFragment_, displayFragment_})
        if (s.IsValid())
            device.DestroyShaderModule(s);
    *this = {};
}
} // namespace duct::render_pipeline_forward
