#include "engine/rendering/postprocess/taa_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <span>
#include <utility>

namespace duct::postprocess {
namespace {
namespace fg = frame_graph;
constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;
constexpr auto kHistoryUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kQueue = fg::FrameQueueIntent::Graphics;
constexpr auto kComputeMask = rhi::ShaderStageMask::Compute;
constexpr auto kLabel = "taa_resolve";

auto EqualExtent(render::Extent2D a, render::Extent2D b) noexcept -> bool {
    return a.width == b.width && a.height == b.height;
}

auto Workgroups(std::uint32_t size) noexcept -> std::uint32_t {
    return size / 8 + (size % 8 != 0);
}
} // namespace

auto TaaPass::FrameIndex(const render::OutputId& output, render::Extent2D extent,
                         const render::ExposureHistoryContext& context) noexcept -> std::uint32_t {
    const auto it = views_.find(output.value);
    if (it == views_.end())
        return 0;
    if (context.cameraCut)
        it->second.nextIndex = 0;
    if (it->second.key != context.key || !EqualExtent(it->second.history.extent, extent))
        return 0;
    return it->second.nextIndex;
}

auto TaaPass::Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                      rhi::detail::PipelineCreationMode mode, bool masked) -> Result<void> {
    auto& bindings = masked ? boundaryBindings_ : bindings_;
    auto& layout = masked ? boundaryLayout_ : layout_;
    auto& pipeline = masked ? boundaryPipeline_ : pipeline_;
    auto& shader = masked ? boundaryShader_ : shader_;
    if (linear_.IsValid() && pipeline.IsValid())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    DUCT_TRY(rhi::ValidateTextureFormatSupport({.format = kFormat, .usage = kHistoryUsage},
                                               device.QueryTextureFormatSupport(kFormat), true));
    constexpr std::array types{
        rhi::BindingType::UniformBuffer,        rhi::BindingType::CombinedImageSampler,
        rhi::BindingType::CombinedImageSampler, rhi::BindingType::CombinedImageSampler,
        rhi::BindingType::CombinedImageSampler, rhi::BindingType::StorageTexture,
        rhi::BindingType::StorageTexture,       rhi::BindingType::CombinedImageSampler,
        rhi::BindingType::CombinedImageSampler};
    if (!bindings.IsValid()) {
        std::array<rhi::BindGroupLayoutEntry, types.size()> entries{};
        for (std::uint32_t i = 0; i < entries.size(); ++i)
            entries[i] = {i, types[i], kComputeMask};
        DUCT_TRY_ASSIGN(bindings, device.CreateBindGroupLayout(
                                      {.bindings = std::span{entries}.first(masked ? 9 : 7),
                                       .debugName = kLabel}));
    }
    if (!layout.IsValid()) {
        DUCT_TRY_ASSIGN(layout, device.CreatePipelineLayout(
                                    {.bindGroupLayouts = {&bindings, 1}, .debugName = kLabel}));
    }
    if (!shader.IsValid()) {
        DUCT_TRY_ASSIGN(auto stage,
                        shaders.FindVariantStage({.shader = {"postprocess.taa_resolve"},
                                                  .variant = masked ? "boundary" : "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Compute, device.GetBackend()));
        DUCT_TRY_ASSIGN(shader, device.CreateShaderModule({.format = stage.bytecode.format,
                                                           .stage = rhi::ShaderStage::Compute,
                                                           .bytecode = stage.bytecode.bytes,
                                                           .entryPoint = "main",
                                                           .debugName = kLabel}));
    }
    if (!pipeline.IsValid()) {
        DUCT_TRY_ASSIGN(pipeline, device.CreateComputePipeline({.computeShader = shader,
                                                                .pipelineLayout = layout,
                                                                .debugName = kLabel,
                                                                .creationMode = mode}));
    }
    if (mode == rhi::detail::PipelineCreationMode::PrewarmIfSeen)
        return Result<void>::Ok();
    if (linear_.IsValid())
        return Result<void>::Ok();
    constexpr std::uint64_t parameterBytes = 16;
    const auto alignment = device.GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    uniformBytes_ = (parameterBytes + alignment - 1) / alignment * alignment;
    rhi::SamplerDesc sampler{.addressU = rhi::AddressMode::ClampToEdge,
                             .addressV = rhi::AddressMode::ClampToEdge,
                             .addressW = rhi::AddressMode::ClampToEdge,
                             .debugName = "taa_point"};
    if (!point_.IsValid()) {
        DUCT_TRY_ASSIGN(point_, gpu.AcquireSampler(sampler));
    }
    sampler.minFilter = sampler.magFilter = rhi::FilterMode::Linear;
    sampler.debugName = "taa_linear";
    DUCT_TRY_ASSIGN(linear_, gpu.AcquireSampler(sampler));
    return Result<void>::Ok();
}

auto TaaPass::Append(gpu_runtime::Runtime& gpu, const shader::Library& shaders, fg::Graph& graph,
                     const render::ColorGraphBinding& color, const render::DepthGraphBinding& depth,
                     fg::ResourceHandle motion, rhi::FrameResourceContext frame,
                     const render::ExposureHistoryContext& context, TaaBoundary boundary)
    -> Result<render::ColorGraphBinding> {
    const auto& output = color.texture.identity.outputId;
    const auto extent = color.texture.extent;
    const auto index = FrameIndex(output, extent, context);
    DUCT_TRY(Prepare(gpu, shaders, rhi::detail::PipelineCreationMode::Demand, boundary.Active()));
    auto& view = views_[output.value];
    const bool replace = !EqualExtent(view.history.extent, extent);
    auto& images = replace ? view.replacement : view.history;
    if (!EqualExtent(images.extent, extent)) {
        if (images.texture[0].IsValid()) {
            auto token = view.lastUse;
            if (!token.IsValid()) {
                DUCT_TRY_ASSIGN(token, gpu.GetDevice().IssueCompletedRetirementToken(
                                           rhi::GpuQueueClass::Graphics, "taa_resize"));
            }
            DUCT_TRY(RetireImages(gpu, images, token));
        }
        images.extent = extent;
    }
    for (auto& texture : images.texture) {
        if (!texture.IsValid()) {
            DUCT_TRY_ASSIGN(texture, gpu.CreateTexture({.width = extent.width,
                                                        .height = extent.height,
                                                        .format = kFormat,
                                                        .usage = kHistoryUsage,
                                                        .debugName = "taa_color_history"}));
        }
    }
    auto& device = gpu.GetDevice();
    auto& builder = graph.GetBuilder();
    const auto import = [&](std::uint32_t page) {
        const auto serial = images.produced[page].value;
        const auto emptyState = device.GetBackend() == rhi::Backend::D3D12
                                    ? rhi::ResourceState::Common
                                    : rhi::ResourceState::Undefined;
        return builder.ImportHistoryTexture(
            "TaaHistory", images.texture[page],
            {.width = extent.width,
             .height = extent.height,
             .usage = kHistoryUsage,
             .format = kFormat,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = kComputeMask,
             .finalShaderReadStages = kComputeMask},
            {.initialized = serial != 0,
             .initialState = serial != 0 ? rhi::ResourceState::ShaderRead : emptyState,
             .lastProducedFrameSerial = serial});
    };
    const bool valid = index != 0;
    const auto write = images.read ^ 1U;
    const auto previous = valid ? import(images.read) : color.texture.resource;
    const auto next = import(write);
    auto resolved = color;
    DUCT_TRY_ASSIGN(resolved.texture.resource,
                    builder.CreateTexture({.width = extent.width,
                                           .height = extent.height,
                                           .usage = kHistoryUsage,
                                           .format = kFormat,
                                           .debugName = "ResolvedSceneColor"}));
    resolved.texture.format = kFormat;

    if (view.slots.size() < frame.framesInFlight)
        view.slots.resize(frame.framesInFlight);
    auto& slot = view.slots[frame.frameSlot];
    if (!slot.uniforms.IsValid()) {
        DUCT_TRY_ASSIGN(slot.uniforms, gpu.CreateBuffer({.size = uniformBytes_,
                                                         .usage = rhi::BufferUsage::Uniform,
                                                         .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                         .debugName = kLabel}));
    }
    auto& group = boundary.Active() ? slot.boundaryGroup : slot.group;
    if (!group.IsValid()) {
        DUCT_TRY_ASSIGN(group, gpu.AllocateBindGroup(
                                   {.layout = boundary.Active() ? boundaryBindings_ : bindings_,
                                    .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                    .debugName = kLabel}));
    }
    const std::array parameters{extent.width, extent.height, valid ? 1U : 0U,
                                (boundary.current != fg::kInvalidResourceHandle ? 1U : 0U) |
                                    (boundary.previous != fg::kInvalidResourceHandle ? 2U : 0U)};
    DUCT_TRY(device.WriteBuffer(slot.uniforms, 0, std::as_bytes(std::span{parameters})));
    const std::array resources{color.texture.resource,
                               depth.texture.resource,
                               motion,
                               previous,
                               resolved.texture.resource,
                               next};
    DUCT_TRY(builder.BeginPass(
        "taa_resolve/" + output.value, fg::PassType::Compute,
        [this, &gpu, &slot, extent, resources, boundary](fg::ExecuteContext& ctx) {
            return Record(gpu, slot, ctx, extent, resources, boundary);
        },
        {.displayName = "TAA Resolve"}));
    for (const auto input : {color.texture.resource, depth.texture.resource, motion})
        DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    for (auto r : {boundary.current, boundary.previous})
        if (r != fg::kInvalidResourceHandle)
            DUCT_TRY(builder.Read(r, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    if (valid)
        DUCT_TRY(builder.Read(previous, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    DUCT_TRY(builder.Write(resolved.texture.resource, rhi::ResourceState::ShaderWrite, kCompute,
                           kQueue, /*fullOverwrite=*/true));
    DUCT_TRY(builder.Write(next, rhi::ResourceState::ShaderWrite, kCompute, kQueue));
    view.pending = Pending{context.key, color.texture.identity.frameSerial, write,
                           index == 64U ? 1U : index + 1U, replace};
    return Result<render::ColorGraphBinding>::Ok(std::move(resolved));
}

auto TaaPass::Record(gpu_runtime::Runtime& gpu, Slot& slot, fg::ExecuteContext& execution,
                     render::Extent2D extent, const std::array<fg::ResourceHandle, 6>& resources,
                     TaaBoundary boundary) const -> Result<void> {
    std::array<rhi::TextureHandle, 8> handles{};
    for (std::size_t i = 0; i < resources.size(); ++i) {
        DUCT_TRY_ASSIGN(handles[i], execution.ResolveTexture(resources[i],
                                                             i < 4 ? fg::FrameAccessIntent::Read
                                                                   : fg::FrameAccessIntent::Write));
    }
    const bool masked = boundary.Active();
    auto group = masked ? slot.boundaryGroup : slot.group;
    if (masked) {
        for (unsigned i = 0; i < 2; ++i) {
            auto r = i == 0 ? boundary.current : boundary.previous;
            if (r == fg::kInvalidResourceHandle)
                handles[6 + i] = handles[0]; // branch is constant dry
            else {
                DUCT_TRY_ASSIGN(handles[6 + i],
                                execution.ResolveTexture(r, fg::FrameAccessIntent::Read));
            }
        }
    }
    if (handles != slot.bound[masked]) {
        std::array<rhi::BindGroupWrite, 9> writes{};
        writes[0] = {.bindGroup = group,
                     .binding = 0,
                     .type = rhi::BindingType::UniformBuffer,
                     .buffer = {.buffer = slot.uniforms, .range = uniformBytes_}};
        for (std::uint32_t i = 0; i < 4; ++i)
            writes[i + 1] = {.bindGroup = group,
                             .binding = i + 1,
                             .type = rhi::BindingType::CombinedImageSampler,
                             .image = {handles[i], i == 3 ? linear_ : point_}};
        for (std::uint32_t i = 4; i < 6; ++i)
            writes[i + 1] = {.bindGroup = group,
                             .binding = i + 1,
                             .type = rhi::BindingType::StorageTexture,
                             .storageTexture = {.texture = handles[i]}};
        if (masked)
            for (unsigned i = 6; i < 8; ++i)
                writes[i + 1] = {.bindGroup = group,
                                 .binding = i + 1,
                                 .type = rhi::BindingType::CombinedImageSampler,
                                 .image = {handles[i], point_}};
        DUCT_TRY(gpu.UpdateBindGroup(std::span{writes}.first(masked ? 9 : 7)));
        slot.bound[masked] = handles;
    }
    auto& commands = execution.commandList;
    DUCT_TRY(commands.SetComputePipeline(masked ? boundaryPipeline_ : pipeline_));
    DUCT_TRY(commands.SetComputeBindGroup(0, masked ? boundaryLayout_ : layout_, group));
    return commands.Dispatch(Workgroups(extent.width), Workgroups(extent.height), 1);
}

void TaaPass::ObserveOff(const render::OutputId& output) noexcept {
    if (const auto it = views_.find(output.value); it != views_.end())
        it->second.off = true;
}

auto TaaPass::EndFrame(gpu_runtime::Runtime& gpu, bool submitted, rhi::GpuRetirementToken token)
    -> Result<void> {
    for (auto it = views_.begin(); it != views_.end();) {
        auto& view = it->second;
        const auto pending = std::exchange(view.pending, std::nullopt);
        const bool off = std::exchange(view.off, false);
        if (submitted && off) {
            DUCT_TRY(Retire(gpu, view, token));
            it = views_.erase(it);
            continue;
        }
        if (submitted && pending) {
            view.lastUse = token;
            if (pending->replace) {
                DUCT_TRY(RetireImages(gpu, view.history, token));
                view.history = std::exchange(view.replacement, {});
            } else {
                DUCT_TRY(RetireImages(gpu, view.replacement, token));
            }
            view.history.read = pending->write;
            view.history.produced[pending->write] = pending->serial;
            view.key = pending->key;
            view.nextIndex = pending->nextIndex;
        }
        ++it;
    }
    return Result<void>::Ok();
}

auto TaaPass::RetireImages(gpu_runtime::Runtime& gpu, Images& images, rhi::GpuRetirementToken token)
    -> Result<void> {
    for (auto& texture : images.texture) {
        if (texture.IsValid()) {
            DUCT_TRY(gpu.RetireTexture(texture, token));
            texture.Reset();
        }
    }
    images = {};
    return Result<void>::Ok();
}

auto TaaPass::Retire(gpu_runtime::Runtime& gpu, View& view, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!gpu.GetDevice().IsDeviceLost()) {
        for (auto& slot : view.slots) {
            if (slot.boundaryGroup.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(slot.boundaryGroup, token));
                slot.boundaryGroup.Reset();
            }
            if (slot.group.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(slot.group, token));
                slot.group.Reset();
            }
            if (slot.uniforms.IsValid()) {
                DUCT_TRY(gpu.RetireBuffer(slot.uniforms, token));
                slot.uniforms.Reset();
            }
        }
        DUCT_TRY(RetireImages(gpu, view.history, token));
        DUCT_TRY(RetireImages(gpu, view.replacement, token));
    }
    return Result<void>::Ok();
}

auto TaaPass::RetireView(gpu_runtime::Runtime& gpu, const render::OutputId& output,
                         rhi::GpuRetirementToken token) -> Result<void> {
    if (auto it = views_.find(output.value); it != views_.end()) {
        DUCT_TRY(Retire(gpu, it->second, token.IsValid() ? token : it->second.lastUse));
        views_.erase(it);
    }
    return Result<void>::Ok();
}

auto TaaPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void> {
    auto& device = gpu.GetDevice();
    for (auto& [id, view] : views_)
        DUCT_TRY(Retire(gpu, view, token));
    if (!device.IsDeviceLost()) {
        for (const auto sampler : {point_, linear_})
            if (sampler.IsValid())
                DUCT_TRY(gpu.ReleaseSampler(sampler, token));
        if (pipeline_.IsValid())
            device.DestroyComputePipeline(pipeline_);
        if (layout_.IsValid())
            device.DestroyPipelineLayout(layout_);
        if (bindings_.IsValid())
            device.DestroyBindGroupLayout(bindings_);
        if (shader_.IsValid())
            device.DestroyShaderModule(shader_);
        if (boundaryPipeline_.IsValid())
            device.DestroyComputePipeline(boundaryPipeline_);
        if (boundaryLayout_.IsValid())
            device.DestroyPipelineLayout(boundaryLayout_);
        if (boundaryBindings_.IsValid())
            device.DestroyBindGroupLayout(boundaryBindings_);
        if (boundaryShader_.IsValid())
            device.DestroyShaderModule(boundaryShader_);
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::postprocess
