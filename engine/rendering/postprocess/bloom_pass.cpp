#include "engine/rendering/postprocess/bloom_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <utility>

namespace duct::postprocess {
namespace {

constexpr log::Category kLogCategory{"Bloom"};
constexpr std::uint32_t kPrefilter = 0, kPrefilterAuto = 1, kDownsample = 2, kUpsample = 3;
constexpr auto kInvalid = frame_graph::kInvalidResourceHandle;
constexpr auto kCompute = frame_graph::FrameAccessStage::ComputeShader;
constexpr auto kQueue = frame_graph::FrameQueueIntent::Graphics;
constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;
constexpr auto kUsage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

struct Parameters {
    float stepX, stepY;
    std::uint32_t width, height;
    float threshold, softKnee, exposure;
};
static_assert(sizeof(Parameters) == 28);
constexpr std::array kPushSizes{28U, 24U, 16U, 16U};

constexpr auto Groups(std::uint32_t count) noexcept -> std::uint32_t {
    return count / 8 + (count % 8 != 0);
}

} // namespace

auto PlanBloomPyramid(render::Extent2D extent, const BloomSettings& settings)
    -> Result<BloomPyramid> {
    if (!settings.enabled)
        return Result<BloomPyramid>::Ok({});
    const auto inRange = [](float value, float minimum, float maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    if (!inRange(settings.intensity, 0.0F, 4.0F) || !inRange(settings.threshold, 0.0F, 16.0F) ||
        !inRange(settings.softKnee, 0.0F, 1.0F) || !inRange(settings.filterRadius, 0.25F, 2.0F)) {
        return Result<BloomPyramid>::Err(ErrorCode::InvalidData,
                                         "Bloom parameters are outside their supported ranges",
                                         ErrorSubsystem::Rendering);
    }

    BloomPyramid pyramid;
    if (settings.intensity == 0.0F || extent.width < 2 || extent.height < 2)
        return Result<BloomPyramid>::Ok(pyramid);
    extent = {extent.width / 2, extent.height / 2};
    while (true) {
        pyramid.extents[pyramid.count++] = extent;
        extent = {extent.width / 2, extent.height / 2};
        if (pyramid.count == kBloomMaxMips || extent.width < 2 || extent.height < 2)
            return Result<BloomPyramid>::Ok(pyramid);
    }
}

auto BloomPass::Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders) -> Result<void> {
    if (sampler_.IsValid())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    DUCT_TRY(rhi::ValidateTextureFormatSupport({.format = kFormat, .usage = kUsage},
                                               device.QueryTextureFormatSupport(kFormat), true));
    const auto create = [&]() -> Result<void> {
        constexpr std::array names{"postprocess.bloom_prefilter",
                                   "postprocess.bloom_prefilter_auto",
                                   "postprocess.bloom_downsample", "postprocess.bloom_upsample"};
        constexpr std::array types{rhi::BindingType::CombinedImageSampler,
                                   rhi::BindingType::StorageTexture,
                                   rhi::BindingType::CombinedImageSampler};
        for (std::uint32_t i = 0; i < programs_.size(); ++i) {
            auto& program = programs_[i];
            DUCT_TRY_ASSIGN(
                auto stage,
                shaders.FindVariantStage(
                    {.shader = {names[i]}, .variant = "default", .entryPoint = {"main"}},
                    shader::Stage::Compute, device.GetBackend()));
            std::array<rhi::BindGroupLayoutEntry, 3> entries{};
            for (std::uint32_t slot = 0; slot < entries.size(); ++slot)
                entries[slot] = {slot, types[slot], rhi::ShaderStageMask::Compute};
            if (i == kPrefilterAuto)
                entries[2].type = rhi::BindingType::ReadOnlyStorageBuffer;
            const auto count = i == kPrefilterAuto || i == kUpsample ? 3U : 2U;
            DUCT_TRY_ASSIGN(program.groupLayout, device.CreateBindGroupLayout(
                                                     {.bindings = std::span{entries}.first(count),
                                                      .debugName = names[i]}));
            const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                              .size = kPushSizes[i]};
            DUCT_TRY_ASSIGN(program.layout, device.CreatePipelineLayout(
                                                {.bindGroupLayouts = {&program.groupLayout, 1},
                                                 .pushConstantRanges = {&push, 1},
                                                 .debugName = names[i]}));
            DUCT_TRY_ASSIGN(program.shader,
                            device.CreateShaderModule({.format = stage.bytecode.format,
                                                       .stage = rhi::ShaderStage::Compute,
                                                       .bytecode = stage.bytecode.bytes,
                                                       .entryPoint = "main",
                                                       .debugName = names[i]}));
            DUCT_TRY_ASSIGN(program.pipeline,
                            device.CreateComputePipeline({.computeShader = program.shader,
                                                          .pipelineLayout = program.layout,
                                                          .debugName = names[i]}));
        }
        DUCT_TRY_ASSIGN(sampler_, gpu.AcquireSampler({.minFilter = rhi::FilterMode::Linear,
                                                      .magFilter = rhi::FilterMode::Linear,
                                                      .addressU = rhi::AddressMode::ClampToEdge,
                                                      .addressV = rhi::AddressMode::ClampToEdge,
                                                      .addressW = rhi::AddressMode::ClampToEdge,
                                                      .debugName = "bloom_linear_clamp"}));
        return Result<void>::Ok();
    };
    auto created = create();
    if (created.IsOk() || device.IsDeviceLost())
        return created;
    auto error = std::move(created).TakeError();
    auto cleanup = Destroy(gpu, {});
    if (cleanup.IsErr())
        error = std::move(error).WithRelated(std::move(cleanup).TakeError());
    return Result<void>::Err(std::move(error));
}

auto BloomPass::Append(frame_graph::Builder& graph, std::string_view outputId,
                       frame_graph::ResourceHandle sceneColor, render::Extent2D extent,
                       frame_graph::ResourceHandle exposureBuffer, float exposure,
                       const BloomSettings& settings, const BloomPyramid& pyramid,
                       BloomFrameSlot& slot) const -> Result<BloomOutput> {
    const bool automatic = exposureBuffer != kInvalid;
    const auto createTexture = [&](render::Extent2D size, const char* name) {
        return graph.CreateTexture({.width = size.width,
                                    .height = size.height,
                                    .usage = kUsage,
                                    .format = kFormat,
                                    .debugName = name});
    };
    slot.dispatchCount = 0;
    const auto append = [&](std::uint32_t index, std::uint32_t binding, std::uint32_t mip,
                            frame_graph::ResourceHandle source, frame_graph::ResourceHandle output,
                            frame_graph::ResourceHandle fine,
                            Parameters constants) -> Result<void> {
        constexpr std::array names{"bloom_prefilter", "bloom_prefilter", "bloom_downsample",
                                   "bloom_upsample"};
        constexpr std::array labels{"Bloom prefilter", "Bloom prefilter", "Bloom downsample",
                                    "Bloom upsample"};
        const auto program = programs_[index];
        const auto size = kPushSizes[index];
        const auto& input = slot.bindings[binding];
        slot.dispatches[slot.dispatchCount++] = {index, binding, source, output, fine};
        DUCT_TRY(graph.BeginPass(
            std::string(names[index]) + "/" + std::string(outputId) + "/" + std::to_string(mip),
            frame_graph::PassType::Compute,
            [=, &input](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto& cmd = ctx.commandList;
                DUCT_TRY(cmd.SetComputePipeline(program.pipeline));
                DUCT_TRY(cmd.SetComputeBindGroup(0, program.layout, input.group));
                DUCT_TRY(cmd.PushConstants(program.layout, rhi::ShaderStageMask::Compute, 0,
                                           std::as_bytes(std::span{&constants, 1}).first(size)));
                return cmd.Dispatch(Groups(constants.width), Groups(constants.height), 1);
            },
            {.displayName = labels[index]}));
        DUCT_TRY(graph.Read(source, rhi::ResourceState::ShaderRead, kCompute, kQueue));
        if (fine != kInvalid)
            DUCT_TRY(graph.Read(fine, rhi::ResourceState::ShaderRead, kCompute, kQueue));
        if (index == kPrefilterAuto)
            DUCT_TRY(graph.Read(exposureBuffer, rhi::ResourceState::ShaderRead, kCompute, kQueue));
        return graph.Write(output, rhi::ResourceState::ShaderWrite, kCompute, kQueue,
                           /*fullOverwrite=*/true);
    };

    std::array<frame_graph::ResourceHandle, kBloomMaxMips> down{};
    for (std::uint32_t i = 0; i < pyramid.count; ++i) {
        const auto dst = pyramid.extents[i];
        const auto src = i == 0 ? extent : pyramid.extents[i - 1];
        DUCT_TRY_ASSIGN(down[i], createTexture(dst, "BloomDown"));
        const auto program = i == 0 ? (automatic ? kPrefilterAuto : kPrefilter) : kDownsample;
        DUCT_TRY(
            append(program, i == 0 ? program : i + 1, i, i == 0 ? sceneColor : down[i - 1], down[i],
                   kInvalid,
                   {1.0F / static_cast<float>(src.width), 1.0F / static_cast<float>(src.height),
                    dst.width, dst.height, settings.threshold, settings.softKnee, exposure}));
    }
    auto coarse = down[pyramid.count - 1];
    for (std::uint32_t i = pyramid.count - 1; i > 0; --i) {
        const auto src = pyramid.extents[i];
        const auto dst = pyramid.extents[i - 1];
        DUCT_TRY_ASSIGN(auto up, createTexture(dst, "BloomUp"));
        DUCT_TRY(append(kUpsample, kBloomMaxMips + i, i - 1, coarse, up, down[i - 1],
                        {settings.filterRadius / static_cast<float>(src.width),
                         settings.filterRadius / static_cast<float>(src.height), dst.width,
                         dst.height, 0.0F, 0.0F, 0.0F}));
        coarse = up;
    }
    return Result<BloomOutput>::Ok(
        {coarse, settings.intensity / static_cast<float>(pyramid.count)});
}

auto BloomPass::Bind(gpu_runtime::Runtime& gpu, const frame_graph::Physicalization& physical,
                     BloomFrameSlot& slot, rhi::BufferHandle exposure) const -> Result<void> {
    const auto resolve = [&](frame_graph::ResourceHandle id) -> Result<rhi::TextureHandle> {
        const auto texture = physical.textureHandles.find(id);
        if (texture == physical.textureHandles.end() || !texture->second.IsValid())
            return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidState,
                                                   "Physicalization omitted a Bloom texture",
                                                   ErrorSubsystem::Rendering);
        return Result<rhi::TextureHandle>::Ok(texture->second);
    };
    for (const auto& dispatch : std::span{slot.dispatches}.first(slot.dispatchCount)) {
        auto& input = slot.bindings[dispatch.binding];
        DUCT_TRY_ASSIGN(const auto source, resolve(dispatch.source));
        DUCT_TRY_ASSIGN(const auto output, resolve(dispatch.output));
        rhi::TextureHandle fine;
        if (dispatch.fine != kInvalid) {
            DUCT_TRY_ASSIGN(fine, resolve(dispatch.fine));
        }
        const auto meter = dispatch.program == kPrefilterAuto ? exposure : rhi::BufferHandle{};
        if (dispatch.program == kPrefilterAuto && !meter.IsValid())
            return Result<void>::Err(ErrorCode::InvalidState, "Bloom exposure buffer is missing",
                                     ErrorSubsystem::Rendering);
        if (!input.group.IsValid()) {
            DUCT_TRY_ASSIGN(input.group, gpu.AllocateBindGroup(
                                             {.layout = programs_[dispatch.program].groupLayout,
                                              .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                              .debugName = "bloom_compute"}));
        }
        if (input.source == source && input.output == output && input.fine == fine &&
            input.exposure == meter)
            continue;

        std::array writes{
            rhi::BindGroupWrite{.bindGroup = input.group,
                                .binding = 0,
                                .type = rhi::BindingType::CombinedImageSampler,
                                .image = {source, sampler_}},
            rhi::BindGroupWrite{.bindGroup = input.group,
                                .binding = 1,
                                .type = rhi::BindingType::StorageTexture,
                                .storageTexture = {.texture = output}},
            rhi::BindGroupWrite{.bindGroup = input.group,
                                .binding = 2,
                                .type = rhi::BindingType::CombinedImageSampler,
                                .image = {fine, sampler_}},
        };
        if (meter.IsValid())
            writes[2] = {.bindGroup = input.group,
                         .binding = 2,
                         .type = rhi::BindingType::ReadOnlyStorageBuffer,
                         .buffer = {.buffer = meter, .range = kExposureBufferBytes, .stride = 4}};
        DUCT_TRY(gpu.UpdateBindGroup(
            std::span{writes}.first(fine.IsValid() || meter.IsValid() ? 3U : 2U)));
        input = {input.group, source, output, fine, meter};
    }
    return Result<void>::Ok();
}

auto BloomPass::Retire(gpu_runtime::Runtime& gpu, BloomFrameSlot& slot,
                       rhi::GpuRetirementToken token) -> Result<void> {
    if (!gpu.GetDevice().IsDeviceLost()) {
        for (auto& input : slot.bindings) {
            if (input.group.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(input.group, token));
                input = {};
            }
        }
    }
    slot = {};
    return Result<void>::Ok();
}

auto BloomPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (sampler_.IsValid()) {
            DUCT_TRY(gpu.ReleaseSampler(sampler_, token));
            sampler_.Reset();
        }
        gpu.CollectRetired();
        for (auto& program : programs_) {
            if (program.pipeline.IsValid())
                device.DestroyComputePipeline(program.pipeline);
            if (program.layout.IsValid())
                device.DestroyPipelineLayout(program.layout);
            if (program.groupLayout.IsValid())
                device.DestroyBindGroupLayout(program.groupLayout);
            if (program.shader.IsValid())
                device.DestroyShaderModule(program.shader);
        }
    } else if (programs_[0].groupLayout.IsValid()) {
        DUCT_LOG_ERROR(kLogCategory, "Device lost: abandoning Bloom compute resources");
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::postprocess
