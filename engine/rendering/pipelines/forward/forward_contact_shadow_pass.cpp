#include "engine/rendering/pipelines/forward/forward_contact_shadow_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <array>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {
namespace {

constexpr auto kUsage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
constexpr auto kFormat = rhi::Format::R8G8B8A8_UNorm;
constexpr auto kCompute = frame_graph::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = frame_graph::FrameQueueIntent::Graphics;
constexpr auto kInvalid = frame_graph::kInvalidResourceHandle;
constexpr auto kProgram = "scene_renderer.contact_shadows";

struct ContactParameters {
    std::array<float, 4> projectionXY;
    std::array<float, 4> inverseXY;
    std::array<float, 4> inverseDepth;
    std::array<float, 4> lightLength;
    std::array<float, 4> clipRange;
    std::array<std::uint32_t, 4> extentPhase;
};
static_assert(sizeof(ContactParameters) == 96);

} // namespace

auto ContactShadowPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library)
    -> Result<void> {
    if (IsPrepared())
        return Result<void>::Ok();
    auto& device = gpu.GetDevice();
    DUCT_TRY(rhi::ValidateTextureFormatSupport(
        {.format = kFormat, .usage = kUsage, .debugName = kProgram},
        device.QueryTextureFormatSupport(kFormat)));
    const auto create = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(const auto package,
                        library.FindVariantStage(
                            {.shader = {kProgram}, .variant = "default", .entryPoint = {"main"}},
                            shader::Stage::Compute, device.GetBackend()));
        const auto descriptor = shader::BuildPipelineLayoutDescriptor(package.reflection);
        DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(descriptor, "PostprocessInput"));
        DUCT_TRY_ASSIGN(groupLayout_, CreateBindGroupLayout(device, *group, kProgram));
        const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                          .size = sizeof(ContactParameters)};
        DUCT_TRY_ASSIGN(layout_,
                        device.CreatePipelineLayout({.bindGroupLayouts = {&groupLayout_, 1},
                                                     .pushConstantRanges = {&push, 1},
                                                     .debugName = kProgram}));
        DUCT_TRY_ASSIGN(shader_, LoadShaderModule(device, package, kProgram));
        DUCT_TRY_ASSIGN(sampler_, gpu.AcquireSampler({.debugName = "contact_shadows_point"}));
        DUCT_TRY_ASSIGN(pipeline_, device.CreateComputePipeline({.computeShader = shader_,
                                                                 .pipelineLayout = layout_,
                                                                 .debugName = kProgram}));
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

auto ContactShadowPass::Append(frame_graph::Builder& graph, ContactShadowFrame& frame,
                               const math::float4x4& projection, render::Extent2D extent,
                               math::float3 viewLight, float length, float fadeDistance,
                               std::uint32_t phase, std::string_view outputId) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto inverse, projection.TryInverse());
    const auto near = inverse * math::float4{0, 0, 0, 1};
    const auto& m = projection.m;
    const auto& im = inverse.m;
    const bool perspective = m[2][3] == -1.0F;
    // Duct's perspective/orthographic matrices only shift x/y under output jitter.
    // Factor their inverse so depth-only candidates don't reconstruct the full position.
    const ContactParameters parameters{
        .projectionXY = {m[0][0], m[1][1], perspective ? -m[2][0] : m[3][0],
                         perspective ? -m[2][1] : m[3][1]},
        .inverseXY = {im[0][0], im[1][1], im[3][0], im[3][1]},
        .inverseDepth = {im[2][2], im[3][2], im[2][3], im[3][3]},
        .lightLength = {viewLight.x, viewLight.y, viewLight.z, length},
        .clipRange = {-near.z / near.w, fadeDistance, perspective ? 1.0F : 0.0F, 0.0F},
        .extentPhase = {extent.width, extent.height, phase, frame.ao != kInvalid ? 1U : 0U}};
    DUCT_TRY_ASSIGN(frame.output, graph.CreateTexture({.width = extent.width,
                                                       .height = extent.height,
                                                       .usage = kUsage,
                                                       .format = kFormat,
                                                       .debugName = "SceneAOContact"}));
    DUCT_TRY(graph.BeginPass(
        "contact_shadows/" + std::string(outputId), frame_graph::PassType::Compute,
        [this, &frame, parameters, extent](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto& commands = ctx.commandList;
            DUCT_TRY(commands.SetComputePipeline(pipeline_));
            DUCT_TRY(commands.SetComputeBindGroup(0, layout_, frame.activeGroup));
            DUCT_TRY(commands.PushConstants(layout_, rhi::ShaderStageMask::Compute, 0,
                                            std::as_bytes(std::span{&parameters, 1})));
            return commands.Dispatch((extent.width + 7U) / 8U, (extent.height + 7U) / 8U, 1);
        },
        {.displayName = "Directional contact shadows"}));
    DUCT_TRY(graph.Read(frame.depth, rhi::ResourceState::ShaderRead, kCompute, kGraphics));
    DUCT_TRY(graph.Read(frame.normal, rhi::ResourceState::ShaderRead, kCompute, kGraphics));
    if (frame.ao != kInvalid)
        DUCT_TRY(graph.Read(frame.ao, rhi::ResourceState::ShaderRead, kCompute, kGraphics));
    return graph.Write(frame.output, rhi::ResourceState::ShaderWrite, kCompute, kGraphics);
}

auto ContactShadowPass::BindFrame(gpu_runtime::Runtime& gpu,
                                  const frame_graph::Physicalization& physicalization,
                                  ContactShadowFrame& frame, rhi::BindGroupHandle& slot) const
    -> Result<void> {
    const auto resolve = [&](frame_graph::ResourceHandle id) -> Result<rhi::TextureHandle> {
        const auto texture = physicalization.textureHandles.find(id);
        if (texture == physicalization.textureHandles.end() || !texture->second.IsValid())
            return Result<rhi::TextureHandle>::Err(
                ErrorCode::InvalidState, "Physicalization omitted a contact shadows texture",
                ErrorSubsystem::Rendering);
        return Result<rhi::TextureHandle>::Ok(texture->second);
    };
    DUCT_TRY_ASSIGN(const auto depth, resolve(frame.depth));
    DUCT_TRY_ASSIGN(const auto normal, resolve(frame.normal));
    // Without AO the shader does not load t2. Bind the already-declared depth input.
    DUCT_TRY_ASSIGN(const auto ao, resolve(frame.ao == kInvalid ? frame.depth : frame.ao));
    DUCT_TRY_ASSIGN(const auto output, resolve(frame.output));
    if (!slot.IsValid()) {
        DUCT_TRY_ASSIGN(slot,
                        gpu.AllocateBindGroup({.layout = groupLayout_,
                                               .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                               .debugName = kProgram}));
    }
    const auto sampled = [&](std::uint32_t binding, rhi::TextureHandle texture) {
        return rhi::BindGroupWrite{.bindGroup = slot,
                                   .binding = binding,
                                   .type = rhi::BindingType::CombinedImageSampler,
                                   .image = {texture, sampler_}};
    };
    const std::array writes{sampled(0, depth), sampled(1, normal), sampled(2, ao),
                            rhi::BindGroupWrite{.bindGroup = slot,
                                                .binding = 3,
                                                .type = rhi::BindingType::StorageTexture,
                                                .storageTexture = {.texture = output}}};
    DUCT_TRY(gpu.UpdateBindGroup(writes));
    frame.activeGroup = slot;
    return Result<void>::Ok();
}

auto ContactShadowPass::Retire(gpu_runtime::Runtime& gpu, std::span<rhi::BindGroupHandle> slots,
                               rhi::GpuRetirementToken token) -> Result<void> {
    for (auto& slot : slots) {
        if (slot.IsValid()) {
            DUCT_TRY(gpu.RetireBindGroup(slot, token));
            slot.Reset();
        }
    }
    return Result<void>::Ok();
}

auto ContactShadowPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!device.IsDeviceLost()) {
        if (sampler_.IsValid())
            DUCT_TRY(gpu.ReleaseSampler(sampler_, token));
        if (pipeline_.IsValid())
            device.DestroyComputePipeline(pipeline_);
        if (layout_.IsValid())
            device.DestroyPipelineLayout(layout_);
        if (groupLayout_.IsValid())
            device.DestroyBindGroupLayout(groupLayout_);
        if (shader_.IsValid())
            device.DestroyShaderModule(shader_);
    }
    *this = {};
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
