#include "engine/rendering/postprocess/exposure_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <array>
#include <span>
#include <string>
#include <utility>

namespace duct::postprocess {
namespace {

constexpr std::uint32_t kClear = 0, kHistogram = 1, kReduce = 2;
constexpr std::uint64_t kMaxSamples = 3840ULL * 2160ULL;
static_assert(kMaxSamples * 8 * 63 <= UINT32_MAX);

constexpr auto DivideUp(std::uint32_t value, std::uint32_t divisor) noexcept -> std::uint32_t {
    return value / divisor + (value % divisor != 0);
}

template <typename Constants>
auto AppendCompute(frame_graph::Builder& graph, const std::string& name,
                   rhi::PipelineHandle pipeline, rhi::PipelineHandle layout,
                   rhi::BindGroupHandle group, Constants constants, std::uint32_t x = 1,
                   std::uint32_t y = 1) -> Result<void> {
    return graph.BeginPass(name, frame_graph::PassType::Compute,
                           [=](frame_graph::ExecuteContext& ctx) -> Result<void> {
                               auto& commands = ctx.commandList;
                               DUCT_TRY(commands.SetComputePipeline(pipeline));
                               DUCT_TRY(commands.SetComputeBindGroup(0, layout, group));
                               DUCT_TRY(
                                   commands.PushConstants(layout, rhi::ShaderStageMask::Compute, 0,
                                                          std::as_bytes(std::span{&constants, 1})));
                               return commands.Dispatch(x, y, 1);
                           });
}

} // namespace

auto ExposurePasses::Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders)
    -> Result<void> {
    if (IsPrepared())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    const auto create = [&]() -> Result<void> {
        const std::array bindings{
            rhi::BindGroupLayoutEntry{.binding = 0,
                                      .type = rhi::BindingType::StorageBuffer,
                                      .stages = rhi::ShaderStageMask::Compute},
            rhi::BindGroupLayoutEntry{.binding = 1,
                                      .type = rhi::BindingType::CombinedImageSampler,
                                      .stages = rhi::ShaderStageMask::Compute},
        };
        DUCT_TRY_ASSIGN(storageLayout_,
                        device.CreateBindGroupLayout({.bindings = std::span{bindings}.first<1>()}));
        DUCT_TRY_ASSIGN(histogramLayout_, device.CreateBindGroupLayout({.bindings = bindings}));
        DUCT_TRY_ASSIGN(sampler_, gpu.AcquireSampler({.minFilter = rhi::FilterMode::Nearest,
                                                      .magFilter = rhi::FilterMode::Nearest,
                                                      .addressU = rhi::AddressMode::ClampToEdge,
                                                      .addressV = rhi::AddressMode::ClampToEdge,
                                                      .addressW = rhi::AddressMode::ClampToEdge,
                                                      .debugName = "exposure_meter_point"}));
        constexpr std::array names{"postprocess.exposure_clear", "postprocess.exposure_histogram",
                                   "postprocess.exposure_reduce"};
        constexpr std::array sizes{4U, 16U, 32U};
        for (std::uint32_t i = 0; i < passes_.size(); ++i) {
            DUCT_TRY_ASSIGN(
                auto package,
                shaders.FindVariantStage(
                    {.shader = {names[i]}, .variant = "default", .entryPoint = {"main"}},
                    shader::Stage::Compute, device.GetBackend()));
            auto& pass = passes_[i];
            DUCT_TRY_ASSIGN(pass.shader,
                            device.CreateShaderModule({.format = package.bytecode.format,
                                                       .stage = rhi::ShaderStage::Compute,
                                                       .bytecode = package.bytecode.bytes,
                                                       .entryPoint = "main",
                                                       .debugName = names[i]}));
            const auto groupLayout = i == kHistogram ? histogramLayout_ : storageLayout_;
            const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                              .size = sizes[i]};
            DUCT_TRY_ASSIGN(pass.layout, device.CreatePipelineLayout(
                                             {.bindGroupLayouts = std::span{&groupLayout, 1},
                                              .pushConstantRanges = std::span{&push, 1}}));
            DUCT_TRY_ASSIGN(pass.pipeline,
                            device.CreateComputePipeline(
                                {.computeShader = pass.shader, .pipelineLayout = pass.layout}));
        }
        return Result<void>::Ok();
    };
    auto created = create();
    if (created.IsOk() || device.IsDeviceLost())
        return created;
    auto error = std::move(created).TakeError();
    auto token = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                      "exposure_prepare_failure");
    auto cleanup =
        std::move(token).AndThen([&](auto completed) { return Destroy(gpu, completed); });
    if (cleanup.IsErr())
        error = std::move(error).WithRelated(std::move(cleanup).TakeError());
    return Result<void>::Err(std::move(error));
}

auto ExposurePasses::IsPrepared() const noexcept -> bool {
    return passes_[kReduce].pipeline.IsValid();
}

auto ExposurePasses::Allocate(gpu_runtime::Runtime& gpu, bool histogram)
    -> Result<rhi::BindGroupHandle> {
    return gpu.AllocateBindGroup({.layout = histogram ? histogramLayout_ : storageLayout_,
                                  .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                  .debugName = "exposure_bindings"});
}

auto ExposurePasses::Bind(gpu_runtime::Runtime& gpu, rhi::BindGroupHandle group,
                          rhi::BufferHandle buffer, rhi::TextureHandle sceneColor) -> Result<void> {
    const std::array writes{
        rhi::BindGroupWrite{
            .bindGroup = group,
            .binding = 0,
            .type = rhi::BindingType::StorageBuffer,
            .buffer = {.buffer = buffer, .range = kExposureBufferBytes, .stride = 4}},
        rhi::BindGroupWrite{.bindGroup = group,
                            .binding = 1,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = sceneColor, .sampler = sampler_}},
    };
    return gpu.UpdateBindGroup(std::span{writes}.first(sceneColor.IsValid() ? 2 : 1));
}

auto ExposurePasses::Append(frame_graph::Builder& graph, std::string_view output,
                            frame_graph::ResourceHandle sceneColor,
                            frame_graph::ResourceHandle exposure, render::Extent2D extent,
                            rhi::BindGroupHandle storage, rhi::BindGroupHandle histogram,
                            bool initialized, bool resetHistory, ExposureReduction reduction)
    -> Result<void> {
    const auto suffix = "/" + std::string(output);
    const auto& clear = passes_[kClear];
    DUCT_TRY(AppendCompute(graph, "exposure_clear" + suffix, clear.pipeline, clear.layout, storage,
                           resetHistory ? 1U : 0U));
    if (initialized) {
        DUCT_TRY(graph.ReadWriteStorage(exposure));
    } else {
        DUCT_TRY(graph.Write(exposure, rhi::ResourceState::ShaderWrite,
                             frame_graph::FrameAccessStage::ComputeShader,
                             frame_graph::FrameQueueIntent::Graphics));
    }
    std::uint32_t stride = 1;
    while (static_cast<std::uint64_t>(DivideUp(extent.width, stride)) *
               DivideUp(extent.height, stride) >
           kMaxSamples)
        ++stride;
    const auto& meter = passes_[kHistogram];
    const std::array constants{extent.width, extent.height, stride, 0U};
    DUCT_TRY(AppendCompute(graph, "exposure_histogram" + suffix, meter.pipeline, meter.layout,
                           histogram, constants, DivideUp(DivideUp(extent.width, stride), 16),
                           DivideUp(DivideUp(extent.height, stride), 16)));
    DUCT_TRY(graph.Read(sceneColor, rhi::ResourceState::ShaderRead,
                        frame_graph::FrameAccessStage::ComputeShader,
                        frame_graph::FrameQueueIntent::Graphics));
    DUCT_TRY(graph.ReadWriteStorage(exposure));
    return AppendReduce(graph, output, exposure, storage, reduction);
}

auto ExposurePasses::AppendReduce(frame_graph::Builder& graph, std::string_view output,
                                  frame_graph::ResourceHandle buffer, rhi::BindGroupHandle group,
                                  ExposureReduction reduction) -> Result<void> {
    const auto& pass = passes_[kReduce];
    DUCT_TRY(AppendCompute(graph, "exposure_reduce/" + std::string(output), pass.pipeline,
                           pass.layout, group, reduction));
    return graph.ReadWriteStorage(buffer);
}

auto ExposurePasses::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (sampler_.IsValid()) {
            DUCT_TRY(gpu.ReleaseSampler(sampler_, token));
            sampler_.Reset();
        }
        for (auto& pass : passes_) {
            if (pass.pipeline.IsValid())
                device.DestroyComputePipeline(pass.pipeline);
            if (pass.layout.IsValid())
                device.DestroyPipelineLayout(pass.layout);
            if (pass.shader.IsValid())
                device.DestroyShaderModule(pass.shader);
        }
        for (auto layout : {storageLayout_, histogramLayout_})
            if (layout.IsValid())
                device.DestroyBindGroupLayout(layout);
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::postprocess
