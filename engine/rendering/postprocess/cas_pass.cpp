#include "engine/rendering/postprocess/cas_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <array>
#include <span>
#include <utility>

namespace duct::postprocess {
namespace {
namespace fg = frame_graph;
constexpr auto kLabel = "cas_sharpen";
constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;
constexpr auto kUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage;
struct Parameters {
    std::uint32_t width, height;
    float sharpness, padding = 0.F;
};
static_assert(sizeof(Parameters) == 16);
} // namespace

auto CasPass::Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders) -> Result<void> {
    if (point_.IsValid())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    DUCT_TRY(rhi::ValidateTextureFormatSupport({.format = kFormat, .usage = kUsage},
                                               device.QueryTextureFormatSupport(kFormat), true));
    constexpr auto compute = rhi::ShaderStageMask::Compute;
    constexpr std::array entries{
        rhi::BindGroupLayoutEntry{0, rhi::BindingType::UniformBuffer, compute},
        rhi::BindGroupLayoutEntry{1, rhi::BindingType::CombinedImageSampler, compute},
        rhi::BindGroupLayoutEntry{2, rhi::BindingType::StorageTexture, compute}};
    if (!bindings_.IsValid()) {
        DUCT_TRY_ASSIGN(bindings_,
                        device.CreateBindGroupLayout({.bindings = entries, .debugName = kLabel}));
    }
    if (!layout_.IsValid()) {
        DUCT_TRY_ASSIGN(layout_, device.CreatePipelineLayout(
                                     {.bindGroupLayouts = {&bindings_, 1}, .debugName = kLabel}));
    }
    if (!shader_.IsValid()) {
        DUCT_TRY_ASSIGN(auto stage,
                        shaders.FindVariantStage({.shader = {"postprocess.cas_sharpen"},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Compute, device.GetBackend()));
        DUCT_TRY_ASSIGN(shader_, device.CreateShaderModule({.format = stage.bytecode.format,
                                                            .stage = rhi::ShaderStage::Compute,
                                                            .bytecode = stage.bytecode.bytes,
                                                            .entryPoint = "main",
                                                            .debugName = kLabel}));
    }
    if (!pipeline_.IsValid()) {
        DUCT_TRY_ASSIGN(pipeline_, device.CreateComputePipeline({.computeShader = shader_,
                                                                 .pipelineLayout = layout_,
                                                                 .debugName = kLabel}));
    }
    const auto alignment = device.GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    uniformBytes_ = (sizeof(Parameters) + alignment - 1) / alignment * alignment;
    DUCT_TRY_ASSIGN(point_, gpu.AcquireSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                                .addressV = rhi::AddressMode::ClampToEdge,
                                                .addressW = rhi::AddressMode::ClampToEdge,
                                                .debugName = "cas_point"}));
    return Result<void>::Ok();
}

auto CasPass::Append(gpu_runtime::Runtime& gpu, const shader::Library& shaders, fg::Graph& graph,
                     const render::ColorGraphBinding& color, rhi::FrameResourceContext frame,
                     float sharpness) -> Result<render::ColorGraphBinding> {
    DUCT_TRY(Prepare(gpu, shaders));
    const auto& id = color.texture.identity.outputId.value;
    auto& slots = views_[id].slots;
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& slot = slots[frame.frameSlot];
    if (!slot.uniform.IsValid()) {
        DUCT_TRY_ASSIGN(slot.uniform, gpu.CreateBuffer({.size = uniformBytes_,
                                                        .usage = rhi::BufferUsage::Uniform,
                                                        .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                        .debugName = kLabel}));
    }
    if (!slot.group.IsValid()) {
        DUCT_TRY_ASSIGN(slot.group,
                        gpu.AllocateBindGroup({.layout = bindings_,
                                               .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                               .debugName = kLabel}));
    }
    const auto extent = color.texture.extent;
    const Parameters parameters{extent.width, extent.height, sharpness};
    DUCT_TRY(
        gpu.GetDevice().WriteBuffer(slot.uniform, 0, std::as_bytes(std::span{&parameters, 1})));
    auto& builder = graph.GetBuilder();
    DUCT_TRY_ASSIGN(const auto output, builder.CreateTexture({.width = extent.width,
                                                              .height = extent.height,
                                                              .usage = kUsage,
                                                              .format = kFormat,
                                                              .debugName = "SharpenedSceneColor"}));
    const auto input = color.texture.resource;
    DUCT_TRY(builder.BeginPass("cas_sharpen/" + id, fg::PassType::Compute,
                               [this, &gpu, &slot, extent, input, output](fg::ExecuteContext& ctx) {
                                   return Record(gpu, slot, ctx, extent, input, output);
                               },
                               {.displayName = "CAS Sharpen"}));
    DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead,
                          fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics));
    DUCT_TRY(builder.Write(output, rhi::ResourceState::ShaderWrite,
                           fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics,
                           /*fullOverwrite=*/true));
    auto sharpened = color;
    sharpened.texture.resource = output;
    sharpened.texture.format = kFormat;
    return Result<render::ColorGraphBinding>::Ok(std::move(sharpened));
}

auto CasPass::Record(gpu_runtime::Runtime& gpu, Slot& slot, fg::ExecuteContext& execution,
                     render::Extent2D extent, fg::ResourceHandle input,
                     fg::ResourceHandle output) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, execution.ResolveTexture(input, fg::FrameAccessIntent::Read));
    DUCT_TRY_ASSIGN(auto target, execution.ResolveTexture(output, fg::FrameAccessIntent::Write));
    if (source != slot.input || target != slot.output) {
        const std::array writes{
            rhi::BindGroupWrite{.bindGroup = slot.group,
                                .binding = 0,
                                .type = rhi::BindingType::UniformBuffer,
                                .buffer = {.buffer = slot.uniform, .range = uniformBytes_}},
            rhi::BindGroupWrite{.bindGroup = slot.group,
                                .binding = 1,
                                .type = rhi::BindingType::CombinedImageSampler,
                                .image = {source, point_}},
            rhi::BindGroupWrite{.bindGroup = slot.group,
                                .binding = 2,
                                .type = rhi::BindingType::StorageTexture,
                                .storageTexture = {.texture = target}},
        };
        DUCT_TRY(gpu.UpdateBindGroup(writes));
        slot.input = source;
        slot.output = target;
    }
    auto& commands = execution.commandList;
    DUCT_TRY(commands.SetComputePipeline(pipeline_));
    DUCT_TRY(commands.SetComputeBindGroup(0, layout_, slot.group));
    return commands.Dispatch((extent.width + 7U) / 8U, (extent.height + 7U) / 8U, 1);
}

void CasPass::ObserveOff(const render::OutputId& output) noexcept {
    if (const auto it = views_.find(output.value); it != views_.end())
        it->second.off = true;
}

auto CasPass::EndFrame(gpu_runtime::Runtime& gpu, bool submitted, rhi::GpuRetirementToken token)
    -> Result<void> {
    for (auto it = views_.begin(); it != views_.end();) {
        if (std::exchange(it->second.off, false) && submitted) {
            DUCT_TRY(Retire(gpu, it->second, token));
            it = views_.erase(it);
        } else {
            ++it;
        }
    }
    return Result<void>::Ok();
}

auto CasPass::Retire(gpu_runtime::Runtime& gpu, View& view, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!gpu.GetDevice().IsDeviceLost()) {
        for (auto& slot : view.slots) {
            if (slot.group.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(slot.group, token));
                slot.group.Reset();
            }
            if (slot.uniform.IsValid()) {
                DUCT_TRY(gpu.RetireBuffer(slot.uniform, token));
                slot.uniform.Reset();
            }
        }
    }
    return Result<void>::Ok();
}

auto CasPass::RetireView(gpu_runtime::Runtime& gpu, const render::OutputId& output,
                         rhi::GpuRetirementToken token) -> Result<void> {
    if (const auto it = views_.find(output.value); it != views_.end()) {
        DUCT_TRY(Retire(gpu, it->second, token));
        views_.erase(it);
    }
    return Result<void>::Ok();
}

auto CasPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void> {
    for (auto& [id, view] : views_)
        DUCT_TRY(Retire(gpu, view, token));
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (point_.IsValid())
            DUCT_TRY(gpu.ReleaseSampler(point_, token));
        if (pipeline_.IsValid())
            device.DestroyComputePipeline(pipeline_);
        if (layout_.IsValid())
            device.DestroyPipelineLayout(layout_);
        if (bindings_.IsValid())
            device.DestroyBindGroupLayout(bindings_);
        if (shader_.IsValid())
            device.DestroyShaderModule(shader_);
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::postprocess
