#include "engine/rendering/pipelines/forward/forward_gtao_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {
namespace {

constexpr std::uint32_t kPrefilter = 0, kMain = 1, kDenoise = 2;
constexpr std::uint32_t kDepthMips = 5;
constexpr auto kUse = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
constexpr auto kCompute = frame_graph::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = frame_graph::FrameQueueIntent::Graphics;

constexpr auto DivideUp(std::uint32_t value, std::uint32_t divisor) noexcept -> std::uint32_t {
    return value / divisor + (value % divisor != 0);
}

} // namespace

auto BuildGtaoParameters(const math::float4x4& projection, render::Extent2D extent,
                         const scene::AmbientOcclusionSettings& ao, std::string_view outputId,
                         std::uint32_t temporalFrameIndex) -> Result<GtaoParameters> {
    const auto invalid = [&](std::string_view why) {
        return Result<GtaoParameters>::Err(ErrorCode::InvalidData,
                                           "XeGTAO view '" + std::string(outputId) +
                                               "': " + std::string(why),
                                           ErrorSubsystem::Rendering);
    };
    const auto& p = projection.m;
    for (const auto& column : p)
        for (const auto value : column)
            if (!std::isfinite(value))
                return invalid("logical projection contains a non-finite coefficient");
    const bool perspective = p[2][3] == -1.0F && p[3][3] == 0.0F;
    const bool orthographic = p[2][3] == 0.0F && p[3][3] == 1.0F;
    if (!(perspective || orthographic) || p[0][0] <= 0.0F || p[1][1] >= 0.0F || p[0][1] != 0.0F ||
        p[0][2] != 0.0F || p[0][3] != 0.0F || p[1][0] != 0.0F || p[1][2] != 0.0F ||
        p[1][3] != 0.0F ||
        (perspective ? (p[3][0] != 0.0F || p[3][1] != 0.0F)
                     : (p[2][0] != 0.0F || p[2][1] != 0.0F))) {
        return invalid("unsupported Duct logical projection");
    }
    const auto positiveDepth = [&](double d) {
        return -(p[3][2] - d * p[3][3]) / (d * p[2][3] - p[2][2]);
    };
    const double n = positiveDepth(0.0);
    const double f = positiveDepth(1.0);
    constexpr double maxFloat = (std::numeric_limits<float>::max)();
    const double inverseX = 1.0 / p[0][0];
    const double inverseY = 1.0 / p[1][1];
    if (!(n >= 0.0 && f > n && f <= maxFloat && inverseX <= maxFloat && -inverseY <= maxFloat))
        return invalid("projection clip distances or inverse scales are not representable");
    const auto nearDepth = static_cast<float>(n);
    const auto farDepth = static_cast<float>(f);
    if (!(farDepth > nearDepth) || (perspective && !(nearDepth / farDepth > 0.0F)))
        return invalid("projection clip range collapses in FP32");

    const auto groupsX = DivideUp(extent.width, 16);
    const auto groupsY = DivideUp(extent.height, 16);
    // The denser 8x8 pass must also fit the RHI's per-axis Dispatch limit.
    if (groupsX == 0 || groupsY == 0 || DivideUp(extent.width, 8) > 65535 ||
        DivideUp(extent.height, 8) > 65535)
        return invalid("invalid compute extent");
    return Result<GtaoParameters>::Ok(
        {.extent = {extent.width, extent.height, 16 * groupsX, 16 * groupsY},
         .depthRadiusIntensity = {nearDepth, farDepth, ao.radius, ao.intensity},
         .inverseProjectionXY = {static_cast<float>(inverseX), static_cast<float>(inverseY),
                                 perspective ? p[2][0] : -p[3][0],
                                 perspective ? p[2][1] : -p[3][1]},
         .projection = {perspective ? 1U : 0U, temporalFrameIndex, 0U, 0U}});
}

auto GtaoPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library) -> Result<void> {
    if (sampler_.IsValid())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    for (const auto format : {rhi::Format::R32_SFloat, rhi::Format::R8_UNorm}) {
        DUCT_TRY(rhi::ValidateTextureFormatSupport(
            {.format = format, .usage = kUse, .debugName = "XeGTAO"},
            device.QueryTextureFormatSupport(format)));
    }
    const auto create = [&]() -> Result<void> {
        constexpr std::array names{"scene_renderer.gtao_prefilter", "scene_renderer.gtao_main",
                                   "scene_renderer.gtao_denoise"};
        const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                          .size = sizeof(GtaoParameters)};
        for (std::size_t i = 0; i < names.size(); ++i) {
            DUCT_TRY_ASSIGN(
                auto package,
                library.FindVariantStage(
                    {.shader = {names[i]}, .variant = "default", .entryPoint = {"main"}},
                    shader::Stage::Compute, device.GetBackend()));
            auto& program = programs_[i];
            const auto descriptor = shader::BuildPipelineLayoutDescriptor(package.reflection);
            DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(descriptor, "PostprocessInput"));
            DUCT_TRY_ASSIGN(program.groupLayout, CreateBindGroupLayout(device, *group, names[i]));
            DUCT_TRY_ASSIGN(program.layout, device.CreatePipelineLayout(
                                                {.bindGroupLayouts = {&program.groupLayout, 1},
                                                 .pushConstantRanges = {&push, 1},
                                                 .debugName = names[i]}));
            DUCT_TRY_ASSIGN(program.shader, LoadShaderModule(device, package, names[i]));
            DUCT_TRY_ASSIGN(program.pipeline,
                            device.CreateComputePipeline({.computeShader = program.shader,
                                                          .pipelineLayout = program.layout,
                                                          .debugName = names[i]}));
        }
        DUCT_TRY_ASSIGN(sampler_, gpu.AcquireSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                                      .addressV = rhi::AddressMode::ClampToEdge,
                                                      .addressW = rhi::AddressMode::ClampToEdge,
                                                      .maxLod = 4.0F,
                                                      .debugName = "gtao_point_clamp"}));
        return Result<void>::Ok();
    };
    auto created = create();
    if (created.IsOk() || device.IsDeviceLost())
        return created;
    auto error = std::move(created).TakeError();
    auto cleaned = Destroy(gpu, {});
    if (cleaned.IsErr())
        error = std::move(error).WithRelated(std::move(cleaned).TakeError());
    return Result<void>::Err(std::move(error));
}

auto GtaoPass::Append(frame_graph::Builder& graph, const GtaoParameters& constants,
                      frame_graph::ResourceHandle depth, frame_graph::ResourceHandle normal,
                      std::string_view outputId, GtaoFrame& frame) const -> Result<void> {
    const auto [w, h, wp, hp] = constants.extent;
    const auto createTerm = [&](const char* name) {
        return graph.CreateTexture({.width = w,
                                    .height = h,
                                    .usage = kUse,
                                    .format = rhi::Format::R8_UNorm,
                                    .debugName = name});
    };
    frame.depth = depth;
    frame.normal = normal;
    DUCT_TRY_ASSIGN(frame.workingDepth, graph.CreateTexture({.width = wp,
                                                             .height = hp,
                                                             .mipLevels = kDepthMips,
                                                             .usage = kUse,
                                                             .format = rhi::Format::R32_SFloat,
                                                             .debugName = "WorkingDepth"}));
    DUCT_TRY_ASSIGN(frame.term, createTerm("WorkingAOTerm"));
    DUCT_TRY_ASSIGN(frame.edges, createTerm("WorkingEdges"));
    DUCT_TRY_ASSIGN(frame.output, createTerm("SpatialGTAO"));
    const auto dispatch = [&](std::uint32_t i, const char* name, const char* label, std::uint32_t x,
                              std::uint32_t y) {
        const auto program = programs_[i];
        return graph.BeginPass(
            std::string(name) + "/" + std::string(outputId), frame_graph::PassType::Compute,
            [&frame, program, constants, i, x,
             y](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto& commands = ctx.commandList;
                DUCT_TRY(commands.SetComputePipeline(program.pipeline));
                DUCT_TRY(commands.SetComputeBindGroup(0, program.layout, frame.activeGroups[i]));
                DUCT_TRY(commands.PushConstants(program.layout, rhi::ShaderStageMask::Compute, 0,
                                                std::as_bytes(std::span{&constants, 1})));
                return commands.Dispatch(x, y, 1);
            },
            {.displayName = label});
    };
    const auto read = [&](frame_graph::ResourceHandle tex) {
        return graph.Read(tex, rhi::ResourceState::ShaderRead, kCompute, kGraphics);
    };
    const auto write = [&](frame_graph::ResourceHandle tex) {
        return graph.Write(tex, rhi::ResourceState::ShaderWrite, kCompute, kGraphics,
                           /*fullOverwrite=*/true);
    };
    // Each padded 16x16 tile initializes all five mip rectangles through separate UAVs.
    DUCT_TRY(dispatch(kPrefilter, "gtao_prefilter", "GTAO depth prefilter", wp / 16, hp / 16));
    DUCT_TRY(read(depth));
    DUCT_TRY(write(frame.workingDepth));
    DUCT_TRY(dispatch(kMain, "gtao_main", "GTAO horizons", DivideUp(w, 8), DivideUp(h, 8)));
    DUCT_TRY(read(frame.workingDepth));
    DUCT_TRY(read(normal));
    DUCT_TRY(write(frame.term));
    DUCT_TRY(write(frame.edges));
    DUCT_TRY(dispatch(kDenoise, "gtao_denoise", "GTAO denoise", wp / 16, DivideUp(h, 8)));
    DUCT_TRY(read(frame.term));
    DUCT_TRY(read(frame.edges));
    DUCT_TRY(read(normal));
    DUCT_TRY(read(frame.workingDepth));
    return write(frame.output);
}

auto GtaoPass::BindFrame(gpu_runtime::Runtime& gpu, const frame_graph::Physicalization& physical,
                         GtaoFrame& frame, GtaoBindGroups& groups) const -> Result<void> {
    const auto resolve = [&](frame_graph::ResourceHandle id) -> Result<rhi::TextureHandle> {
        const auto tex = physical.textureHandles.find(id);
        if (tex == physical.textureHandles.end() || !tex->second.IsValid())
            return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidState,
                                                   "Physicalization omitted a XeGTAO texture",
                                                   ErrorSubsystem::Rendering);
        return Result<rhi::TextureHandle>::Ok(tex->second);
    };
    DUCT_TRY_ASSIGN(const auto depth, resolve(frame.depth));
    DUCT_TRY_ASSIGN(const auto normal, resolve(frame.normal));
    DUCT_TRY_ASSIGN(const auto working, resolve(frame.workingDepth));
    DUCT_TRY_ASSIGN(const auto term, resolve(frame.term));
    DUCT_TRY_ASSIGN(const auto edges, resolve(frame.edges));
    DUCT_TRY_ASSIGN(const auto output, resolve(frame.output));
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (!groups[i].IsValid()) {
            DUCT_TRY_ASSIGN(groups[i], gpu.AllocateBindGroup(
                                           {.layout = programs_[i].groupLayout,
                                            .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                            .debugName = "gtao_compute"}));
        }
    }
    const auto sampled = [&](std::uint32_t pass, std::uint32_t slot, rhi::TextureHandle texture) {
        return rhi::BindGroupWrite{.bindGroup = groups[pass],
                                   .binding = slot,
                                   .type = rhi::BindingType::CombinedImageSampler,
                                   .image = {texture, sampler_}};
    };
    const auto uav = [&](std::uint32_t pass, std::uint32_t slot, rhi::TextureHandle texture,
                         std::uint32_t mip = 0) {
        return rhi::BindGroupWrite{.bindGroup = groups[pass],
                                   .binding = slot,
                                   .type = rhi::BindingType::StorageTexture,
                                   .storageTexture = {.texture = texture, .baseMipLevel = mip}};
    };
    const std::array writes{uav(kPrefilter, 0, working, 0),
                            uav(kPrefilter, 1, working, 1),
                            uav(kPrefilter, 2, working, 2),
                            uav(kPrefilter, 3, working, 3),
                            uav(kPrefilter, 4, working, 4),
                            sampled(kPrefilter, 5, depth),
                            sampled(kMain, 0, working),
                            sampled(kMain, 1, normal),
                            uav(kMain, 2, term),
                            uav(kMain, 3, edges),
                            sampled(kDenoise, 0, term),
                            sampled(kDenoise, 1, edges),
                            sampled(kDenoise, 2, normal),
                            sampled(kDenoise, 3, working),
                            uav(kDenoise, 4, output)};
    DUCT_TRY(gpu.UpdateBindGroup(writes));
    frame.activeGroups = groups;
    return Result<void>::Ok();
}

auto GtaoPass::Retire(gpu_runtime::Runtime& gpu, std::span<GtaoBindGroups> slots,
                      rhi::GpuRetirementToken token) -> Result<void> {
    for (auto& groups : slots) {
        for (auto& group : groups) {
            if (group.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(group, token));
                group.Reset();
            }
        }
    }
    return Result<void>::Ok();
}

auto GtaoPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (sampler_.IsValid()) {
            DUCT_TRY(gpu.ReleaseSampler(sampler_, token));
            sampler_.Reset();
        }
        for (const auto& program : programs_) {
            if (program.pipeline.IsValid())
                device.DestroyComputePipeline(program.pipeline);
            if (program.layout.IsValid())
                device.DestroyPipelineLayout(program.layout);
            if (program.groupLayout.IsValid())
                device.DestroyBindGroupLayout(program.groupLayout);
            if (program.shader.IsValid())
                device.DestroyShaderModule(program.shader);
        }
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
