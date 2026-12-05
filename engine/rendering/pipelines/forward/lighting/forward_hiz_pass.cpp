#include "forward_hiz_pass.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include <algorithm>
#include <bit>

namespace duct::render_pipeline_forward {
namespace fg = frame_graph;
using namespace rhi;

auto ForwardPyramidSlot::Retire(gpu_runtime::Runtime& gpu, GpuRetirementToken token)
    -> Result<void> {
    for (auto& group : groups) {
        if (group.IsValid())
            DUCT_TRY(gpu.RetireBindGroup(group, token));
        group.Reset();
    }
    groups.clear();
    return Result<void>::Ok();
}

void ForwardPyramidReduction::Destroy(Device& device) noexcept {
    base.Destroy(device);
    reduce.Destroy(device);
}

auto ForwardPyramidReduction::Append(fg::Builder& graph, gpu_runtime::Runtime& gpu,
                                     ForwardPyramidSlot& slot, fg::TextureDesc desc,
                                     fg::ResourceHandle source, fg::ResourceHandle maskColor,
                                     SamplerHandle point, std::string name)
    -> Result<fg::ResourceHandle> {
    const auto levels = desc.mipLevels;
    if (slot.groups.size() < levels)
        slot.groups.resize(levels);
    for (unsigned i = 0; i < levels; ++i) {
        if (!slot.groups[i].IsValid()) {
            DUCT_TRY_ASSIGN(
                slot.groups[i],
                gpu.AllocateBindGroup({.layout = i ? reduce.bindings : base.bindings,
                                       .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                       .debugName = desc.debugName}));
        }
    }
    DUCT_TRY_ASSIGN(auto image, graph.CreateTexture(desc));
    DUCT_TRY(graph.BeginPass(
        std::move(name), fg::PassType::Compute,
        [=, this, &gpu, groups = slot.groups](fg::ExecuteContext& ctx) -> Result<void> {
            using enum fg::FrameAccessIntent;
            DUCT_TRY_ASSIGN(auto tex, ctx.ResolveTexture(image, Write));
            DUCT_TRY_ASSIGN(auto src, ctx.ResolveTexture(source, Read));
            const ResourceBarrierDesc hazard{
                .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = tex},
                .before = ResourceState::ShaderWrite,
                .after = ResourceState::ShaderWrite};
            for (unsigned i = 0; i < levels; ++i) {
                auto group = groups[i];
                const auto& p = i ? reduce : base;
                std::array<BindGroupWrite, 3> writes{};
                writes[0] =
                    i ? BindGroupWrite{.bindGroup = group,
                                       .binding = 0,
                                       .type = BindingType::StorageTexture,
                                       .storageTexture = {.texture = tex,
                                                          .baseMipLevel = i - 1,
                                                          .access =
                                                              StorageTextureAccess::ReadWrite}}
                      : BindGroupWrite{.bindGroup = group,
                                       .binding = 0,
                                       .type = BindingType::CombinedImageSampler,
                                       .image = {src, point}};
                writes[1] = {.bindGroup = group,
                             .binding = 1,
                             .type = BindingType::StorageTexture,
                             .storageTexture = {.texture = tex, .baseMipLevel = i}};
                unsigned count = 2;
                if (i == 0 && maskColor != fg::kInvalidResourceHandle) {
                    DUCT_TRY_ASSIGN(auto color, ctx.ResolveTexture(maskColor, Read));
                    writes[count++] = {.bindGroup = group,
                                       .binding = 2,
                                       .type = BindingType::CombinedImageSampler,
                                       .image = {color, point}};
                }
                DUCT_TRY(gpu.UpdateBindGroup(std::span{writes}.first(count)));
                auto& cmd = ctx.commandList;
                if (i)
                    DUCT_TRY(cmd.TransitionResources({&hazard, 1}));
                DUCT_TRY(cmd.SetComputePipeline(p.pipeline));
                DUCT_TRY(cmd.SetComputeBindGroup(0, p.layout, group));
                DUCT_TRY(cmd.Dispatch((std::max(1U, desc.width >> i) + 7) / 8,
                                      (std::max(1U, desc.height >> i) + 7) / 8, 1));
            }
            return Result<void>::Ok();
        },
        {.displayName = desc.debugName, .preferredQueue = GpuQueueClass::Graphics}));
    for (auto input : {source, maskColor})
        if (input != fg::kInvalidResourceHandle)
            DUCT_TRY(graph.Read(input, ResourceState::ShaderRead,
                                fg::FrameAccessStage::ComputeShader,
                                fg::FrameQueueIntent::Graphics));
    DUCT_TRY(graph.Write(image, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                         fg::FrameQueueIntent::Graphics, true));
    return Result<fg::ResourceHandle>::Ok(image);
}

auto ForwardHiZPass::Append(fg::Builder& graph, gpu_runtime::Runtime& gpu,
                            const shader::Library& shaders, ForwardPyramidSlot& slot,
                            fg::ResourceHandle depth, unsigned width, unsigned height,
                            SamplerHandle point, std::string_view output)
    -> Result<fg::ResourceHandle> {
    DUCT_TRY(reduction_.base.Ensure(gpu.GetDevice(), shaders, "scene_renderer.hiz_downsample"));
    DUCT_TRY(
        reduction_.reduce.Ensure(gpu.GetDevice(), shaders, "scene_renderer.hiz_downsample_mip"));
    auto w = std::bit_ceil((width + 1) / 2), h = std::bit_ceil((height + 1) / 2);
    return reduction_.Append(
        graph, gpu, slot,
        {.width = w,
         .height = h,
         .mipLevels = static_cast<unsigned>(std::bit_width(std::max(w, h))),
         .usage = TextureUsage::Storage | TextureUsage::Sampled | TextureUsage::TransferSrc,
         .format = Format::R32_SFloat,
         .debugName = "ForwardHiZ"},
        depth, fg::kInvalidResourceHandle, point, "forward_hiz/" + std::string(output));
}
} // namespace duct::render_pipeline_forward
