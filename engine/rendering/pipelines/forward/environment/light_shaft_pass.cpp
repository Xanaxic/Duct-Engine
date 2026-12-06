#include "engine/rendering/pipelines/forward/light_shaft_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {
namespace {
namespace fg = frame_graph;

constexpr std::array kShaderNames{"scene_renderer.light_shaft_mask",
                                  "scene_renderer.light_shaft_radial",
                                  "scene_renderer.light_shaft_composite"};
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = fg::FrameQueueIntent::Graphics;
constexpr auto kUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage;
constexpr auto kOutputUsage =
    kUsage | rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::TransferSrc;
constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;

struct ShaftParameters {
    std::array<std::uint32_t, 4> extents;
    std::array<float, 4> sunUvScale;
    std::array<float, 4> sunDirection;
    std::array<float, 4> sunRadiance;
    std::array<float, 4> inverseXY;
    std::array<float, 4> inverseDepth;
};
static_assert(sizeof(ShaftParameters) == 96);
struct RadialParameters {
    std::array<std::uint32_t, 4> extents;
    std::array<float, 4> sunUvScale;
    LightShaftRadialKernel kernel;
};
static_assert(sizeof(RadialParameters) == 48);

enum PassSlot : std::size_t { Mask, Fine, Coarse, Composite };
constexpr std::array<std::size_t, 4> kProgramForSlot{0, 1, 1, 2};

auto Smoothstep(float a, float b, float value) noexcept -> float {
    const float t = std::clamp((value - a) / (b - a), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}
} // namespace

auto LightShaftRadialKernels() noexcept -> std::array<LightShaftRadialKernel, 2> {
    constexpr double samples = 144.0;
    static const auto kernels = [] {
        const double q = std::pow(0.50, 1.0 / samples);
        const double d = std::pow(0.05, 1.0 / samples);
        const auto kernel = [](double base, double start, double decay) -> LightShaftRadialKernel {
            return {static_cast<float>(base), static_cast<float>(start), static_cast<float>(decay),
                    static_cast<float>((1.0 - decay) / (1.0 - std::pow(decay, 12.0)))};
        };
        return std::array{kernel(q, std::sqrt(q), d),
                          kernel(std::pow(q, 12.0), 1.0, std::pow(d, 12.0))};
    }();
    return kernels;
}

auto ProjectLightShaftSun(const math::float4x4& renderProjection,
                          math::float3 viewDirection) noexcept -> std::optional<LightShaftSun> {
    if (renderProjection.m[2][3] != -1.0F)
        return std::nullopt;
    const auto clip =
        renderProjection * math::float4{viewDirection.x, viewDirection.y, viewDirection.z, 0.0F};
    if (clip.w <= 0.0F)
        return std::nullopt;
    const math::float2 uv{0.5F * (clip.x / clip.w + 1.0F), 0.5F * (clip.y / clip.w + 1.0F)};
    const float edge = std::max({0.0F, -uv.x, uv.x - 1.0F, -uv.y, uv.y - 1.0F});
    if (edge >= 0.20F)
        return std::nullopt;
    // Perspective view forward is -Z, so clip.w equals dot(cameraForward, L).
    const float fade =
        Smoothstep(0.02F, 0.15F, clip.w) * (0.5F + 0.5F * std::cos(math::kPi * edge / 0.20F));
    if (fade <= 0.0F)
        return std::nullopt;
    return LightShaftSun{uv, fade};
}

auto LightShaftPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library,
                            bool waterline) -> Result<void> {
    const size_t offset = waterline ? 3 : 0;
    if (programs_[offset + 2].pipeline.IsValid() && IsPrepared())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    DUCT_TRY(rhi::ValidateTextureFormatSupport(
        {.format = kFormat, .usage = kOutputUsage, .debugName = "Directional light shafts"},
        device.QueryTextureFormatSupport(kFormat)));
    const auto create = [&]() -> Result<void> {
        for (std::size_t i = 0; i < kShaderNames.size(); ++i) {
            const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                              .size = i == kProgramForSlot[Fine]
                                                          ? sizeof(RadialParameters)
                                                          : sizeof(ShaftParameters)};
            const auto name = kShaderNames[i];
            DUCT_TRY_ASSIGN(const auto package,
                            library.FindVariantStage({.shader = {name},
                                                      .variant = waterline ? "split" : "default",
                                                      .entryPoint = {"main"}},
                                                     shader::Stage::Compute, device.GetBackend()));
            const auto descriptor = shader::BuildPipelineLayoutDescriptor(package.reflection);
            DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(descriptor, "PostprocessInput"));
            auto& p = programs_[offset + i];
            DUCT_TRY_ASSIGN(p.groupLayout, CreateBindGroupLayout(device, *group, name));
            DUCT_TRY_ASSIGN(p.layout,
                            device.CreatePipelineLayout({.bindGroupLayouts = {&p.groupLayout, 1},
                                                         .pushConstantRanges = {&push, 1},
                                                         .debugName = name}));
            DUCT_TRY_ASSIGN(p.shader, LoadShaderModule(device, package, name));
            DUCT_TRY_ASSIGN(p.pipeline, device.CreateComputePipeline({.computeShader = p.shader,
                                                                      .pipelineLayout = p.layout,
                                                                      .debugName = name}));
        }
        if (!sampler_.IsValid()) {
            DUCT_TRY_ASSIGN(sampler_, gpu.AcquireSampler({.minFilter = rhi::FilterMode::Linear,
                                                          .magFilter = rhi::FilterMode::Linear,
                                                          .addressU = rhi::AddressMode::ClampToEdge,
                                                          .addressV = rhi::AddressMode::ClampToEdge,
                                                          .debugName = "light_shaft_linear"}));
        }
        return Result<void>::Ok();
    };
    auto created = create();
    if (created.IsOk() || device.IsDeviceLost())
        return created;
    auto error = std::move(created).TakeError();
    for (unsigned j = 0; j < 3; ++j) {
        auto& p = programs_[offset + j];
        if (p.pipeline.IsValid())
            device.DestroyComputePipeline(p.pipeline);
        if (p.layout.IsValid())
            device.DestroyPipelineLayout(p.layout);
        if (p.groupLayout.IsValid())
            device.DestroyBindGroupLayout(p.groupLayout);
        if (p.shader.IsValid())
            device.DestroyShaderModule(p.shader);
        p = {};
    }
    return Result<void>::Err(std::move(error));
}

auto LightShaftPass::Append(fg::Builder& graph, LightShaftFrame& frame,
                            const math::float4x4& projection, render::Extent2D extent,
                            const LightShaftSun& sun, math::float3 viewDirection,
                            math::float3 irradiance, float intensity, std::string_view outputId,
                            std::optional<rhi::TextureOptimizedClearValue> outputClear) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto inverse, projection.TryInverse());
    const auto& m = inverse.m;
    const render::Extent2D half{(extent.width + 1) / 2, (extent.height + 1) / 2};
    const ShaftParameters parameters{
        .extents = {extent.width, extent.height, half.width, half.height},
        .sunUvScale = {sun.uv.x, sun.uv.y, 0.12F * intensity * sun.fade, 0},
        .sunDirection = {viewDirection.x, viewDirection.y, viewDirection.z, 0},
        .sunRadiance = {irradiance.x / math::kPi, irradiance.y / math::kPi,
                        irradiance.z / math::kPi, 0},
        .inverseXY = {m[0][0], m[1][1], m[3][0], m[3][1]},
        .inverseDepth = {m[2][2], m[3][2], m[2][3], m[3][3]}};
    const auto create = [&](render::Extent2D size, rhi::TextureUsage usage, const char* name) {
        return graph.CreateTexture(
            {.width = size.width,
             .height = size.height,
             .usage = usage,
             .format = kFormat,
             .optimizedClearValue = usage == kOutputUsage ? outputClear : std::nullopt,
             .debugName = name});
    };
    DUCT_TRY_ASSIGN(frame.mask, create(half, kUsage, "LightShaftMask"));
    DUCT_TRY_ASSIGN(frame.radialFine, create(half, kUsage, "LightShaftRadialFine"));
    DUCT_TRY_ASSIGN(frame.radial, create(half, kUsage, "LightShaftRadial"));
    DUCT_TRY_ASSIGN(frame.output, create(extent, kOutputUsage, "LightShaftColor"));
    const auto pass = [&](PassSlot slot, const auto& constants, const char* name, const char* label,
                          render::Extent2D size, std::initializer_list<fg::ResourceHandle> inputs,
                          fg::ResourceHandle output) -> Result<void> {
        const bool split = frame.coverage != fg::kInvalidResourceHandle;
        const auto p = programs_[kProgramForSlot[slot] + (split ? 3 : 0)];
        DUCT_TRY(graph.BeginPass(
            std::string(name) + "/" + std::string(outputId), fg::PassType::Compute,
            [p, constants, slot, size, split, &frame](fg::ExecuteContext& ctx) -> Result<void> {
                auto& commands = ctx.commandList;
                DUCT_TRY(commands.SetComputePipeline(p.pipeline));
                DUCT_TRY(commands.SetComputeBindGroup(0, p.layout,
                                                      frame.groups[slot + (split ? 4 : 0)]));
                DUCT_TRY(commands.PushConstants(p.layout, rhi::ShaderStageMask::Compute, 0,
                                                std::as_bytes(std::span{&constants, 1})));
                return commands.Dispatch((size.width + 7U) / 8U, (size.height + 7U) / 8U, 1);
            },
            {.displayName = label}));
        if (split)
            DUCT_TRY(
                graph.Read(frame.coverage, rhi::ResourceState::ShaderRead, kCompute, kGraphics));
        for (const auto texture : inputs)
            DUCT_TRY(graph.Read(texture, rhi::ResourceState::ShaderRead, kCompute, kGraphics));
        // The composite can be a later color attachment; a UAV write cannot initialize its
        // D3D12 attachment metadata after an alias handoff.
        return graph.Write(output, rhi::ResourceState::ShaderWrite, kCompute, kGraphics,
                           /*fullOverwrite=*/slot != Composite);
    };
    DUCT_TRY(pass(Mask, parameters, "light_shaft_mask", "Light shafts: mask", half,
                  {frame.input, frame.depth, frame.normal}, frame.mask));
    const auto kernels = LightShaftRadialKernels();
    DUCT_TRY(pass(Fine, RadialParameters{parameters.extents, parameters.sunUvScale, kernels[0]},
                  "light_shaft_radial_fine", "Light shafts: fine radial", half, {frame.mask},
                  frame.radialFine));
    DUCT_TRY(pass(Coarse, RadialParameters{parameters.extents, parameters.sunUvScale, kernels[1]},
                  "light_shaft_radial_coarse", "Light shafts: coarse radial", half,
                  {frame.radialFine}, frame.radial));
    return pass(Composite, parameters, "light_shaft_composite", "Light shafts: composite", extent,
                {frame.input, frame.radial, frame.depth, frame.normal}, frame.output);
}

auto LightShaftPass::BindFrame(gpu_runtime::Runtime& gpu, const fg::Physicalization& physical,
                               LightShaftFrame& frame, LightShaftGroups& groups) const
    -> Result<void> {
    const auto resolve = [&](fg::ResourceHandle id) -> Result<rhi::TextureHandle> {
        const auto texture = physical.textureHandles.find(id);
        if (texture == physical.textureHandles.end() || !texture->second.IsValid())
            return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidState,
                                                   "Physicalization omitted a light shaft texture",
                                                   ErrorSubsystem::Rendering);
        return Result<rhi::TextureHandle>::Ok(texture->second);
    };
    DUCT_TRY_ASSIGN(const auto input, resolve(frame.input));
    DUCT_TRY_ASSIGN(const auto depth, resolve(frame.depth));
    DUCT_TRY_ASSIGN(const auto normal, resolve(frame.normal));
    DUCT_TRY_ASSIGN(const auto mask, resolve(frame.mask));
    DUCT_TRY_ASSIGN(const auto radialFine, resolve(frame.radialFine));
    DUCT_TRY_ASSIGN(const auto radial, resolve(frame.radial));
    DUCT_TRY_ASSIGN(const auto output, resolve(frame.output));
    rhi::TextureHandle coverage{};
    if (frame.coverage != fg::kInvalidResourceHandle) {
        DUCT_TRY_ASSIGN(coverage, resolve(frame.coverage));
    }
    const auto bind = [&](PassSlot slot, std::span<const rhi::TextureHandle> images,
                          rhi::TextureHandle target) -> Result<void> {
        const auto index = kProgramForSlot[slot];
        auto& group = groups[slot + (coverage.IsValid() ? 4 : 0)];
        if (!group.IsValid()) {
            DUCT_TRY_ASSIGN(
                group, gpu.AllocateBindGroup(
                           {.layout = programs_[index + (coverage.IsValid() ? 3 : 0)].groupLayout,
                            .kind = gpu_runtime::DescriptorKind::StorageTexture,
                            .debugName = kShaderNames[index]}));
        }
        std::array<rhi::BindGroupWrite, 6> writes;
        std::uint32_t binding = 0;
        for (const auto texture : images) {
            writes[binding] = {.bindGroup = group,
                               .binding = binding,
                               .type = rhi::BindingType::CombinedImageSampler,
                               .image = {texture, sampler_}};
            ++binding;
        }
        writes[binding] = {.bindGroup = group,
                           .binding = binding,
                           .type = rhi::BindingType::StorageTexture,
                           .storageTexture = {.texture = target}};
        if (coverage.IsValid()) {
            ++binding;
            writes[binding] = {.bindGroup = group,
                               .binding = 5,
                               .type = rhi::BindingType::CombinedImageSampler,
                               .image = {coverage, sampler_}};
        }
        return gpu.UpdateBindGroup(std::span{writes}.first(binding + 1));
    };
    DUCT_TRY(bind(Mask, std::array{input, depth, normal}, mask));
    DUCT_TRY(bind(Fine, std::array{mask}, radialFine));
    DUCT_TRY(bind(Coarse, std::array{radialFine}, radial));
    DUCT_TRY(bind(Composite, std::array{input, radial, depth, normal}, output));
    frame.groups = groups;
    return Result<void>::Ok();
}

auto LightShaftPass::Retire(gpu_runtime::Runtime& gpu, std::span<LightShaftGroups> slots,
                            rhi::GpuRetirementToken token) -> Result<void> {
    for (auto& slot : slots)
        for (auto& group : slot)
            if (group.IsValid()) {
                DUCT_TRY(gpu.RetireBindGroup(group, token));
                group.Reset();
            }
    return Result<void>::Ok();
}

auto LightShaftPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (sampler_.IsValid()) {
            DUCT_TRY(gpu.ReleaseSampler(sampler_, token));
            sampler_.Reset();
        }
        for (const auto& p : programs_) {
            if (p.pipeline.IsValid())
                device.DestroyComputePipeline(p.pipeline);
            if (p.layout.IsValid())
                device.DestroyPipelineLayout(p.layout);
            if (p.groupLayout.IsValid())
                device.DestroyBindGroupLayout(p.groupLayout);
            if (p.shader.IsValid())
                device.DestroyShaderModule(p.shader);
        }
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
