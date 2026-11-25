#include "engine/rendering/pipelines/forward/camera_medium_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/pipelines/forward/physical_sky_pass.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <cmath>

namespace duct::render_pipeline_forward {
namespace {

namespace fg = frame_graph;
using namespace rhi;
constexpr auto kHdr = Format::R16G16B16A16_SFloat;
constexpr auto kAerialUsage = TextureUsage::Sampled | TextureUsage::Storage;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = fg::FrameQueueIntent::Graphics;
constexpr auto kAerialReaders = ShaderStageMask::Compute | ShaderStageMask::Fragment;
constexpr unsigned kWidth = 256, kHeight = 128;

auto Sample(BindGroupHandle group, unsigned slot, TextureHandle texture, SamplerHandle sampler)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = slot,
            .type = BindingType::CombinedImageSampler,
            .image = {.texture = texture, .sampler = sampler}};
}

auto Store(BindGroupHandle group, unsigned slot, TextureHandle texture) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = slot,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = texture}};
}

} // namespace

auto BuildAerialParameters(const scene_renderer::RenderViewData& camera,
                           const scene::PhysicalSkySettings& settings,
                           const scene_renderer::PhysicalSun& sun) -> Result<AerialParameters> {
    DUCT_TRY_ASSIGN(const auto inverse, camera.viewProjectionMatrix.TryInverse());
    const auto point = [&](float x, float y, float depth) {
        const auto v = inverse * math::float4{x, y, depth, 1.0F};
        return math::float3{v.x, v.y, v.z} / v.w;
    };
    const bool ortho = camera.projectionMatrix.m[2][3] == 0.0F;
    const auto eye = camera.cameraPosition;
    const auto origin = ortho ? point(-1, -1, 0) : eye;
    const auto farCorner = point(-1, -1, 1);
    const auto dx = point(1, -1, 1) - farCorner;
    const auto dy = point(-1, 1, 1) - farCorner;
    float distance = 0.0F;
    for (float y : {-1.0F, 1.0F})
        for (float x : {-1.0F, 1.0F})
            distance =
                std::max(distance, math::Length(point(x, y, 1) - (ortho ? point(x, y, 0) : eye)));
    if (!std::isfinite(distance) || distance <= 0.0F || !math::IsFinite(farCorner) ||
        !math::IsFinite(dx) || !math::IsFinite(dy) || !math::IsFinite(origin)) {
        return Result<AerialParameters>::Err(ErrorCode::InvalidData,
                                             "Aerial perspective requires a finite camera frustum",
                                             ErrorSubsystem::Rendering);
    }
    const auto rgb = sun.irradiance * settings.skyIntensity;
    const auto& d = sun.direction;
    const auto& ground = settings.skyGroundAlbedo;
    return Result<AerialParameters>::Ok({
        .originOrtho = {origin.x, origin.y, origin.z, ortho ? 1.0F : 0.0F},
        .farOriginDistance = {farCorner.x, farCorner.y, farCorner.z, distance},
        .farXAxisHaze = {dx.x, dx.y, dx.z, settings.skyHaze},
        .farYAxisOzone = {dy.x, dy.y, dy.z, settings.skyOzone},
        .sunDirection = {d.x, d.y, d.z, 0.0F},
        .groundAlbedo = {ground.x, ground.y, ground.z, 0.0F},
        .irradiance = {rgb.x, rgb.y, rgb.z, 0.0F},
    });
}

auto MediumFrame::ReadAerial(fg::Builder& graph, fg::FrameAccessStage stage) const -> Result<void> {
    for (const auto atlas : aerial)
        if (atlas != fg::kInvalidResourceHandle)
            DUCT_TRY(graph.Read(atlas, ResourceState::ShaderRead, stage, kGraphics));
    return Result<void>::Ok();
}

void MediumView::EndFrame(bool submittedFrame) noexcept {
    if (submittedFrame && recorded)
        submitted = recorded;
    recorded.reset();
}

auto CameraMediumPass::EnsureProgram(Program& p, const shader::Library& shaders, const char* name,
                                     std::uint32_t pushBytes) -> Result<void> {
    if (p.pipeline.IsValid())
        return Result<void>::Ok();
    auto& device = gpu_->GetDevice();
    DUCT_TRY_ASSIGN(
        const auto package,
        shaders.FindVariantStage({.shader = {name}, .variant = "default", .entryPoint = {"main"}},
                                 shader::Stage::Compute, device.GetBackend()));
    if (!p.group.IsValid()) {
        const auto layout = shader::BuildPipelineLayoutDescriptor(package.reflection);
        DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(layout, "PostprocessInput"));
        DUCT_TRY_ASSIGN(p.group, CreateBindGroupLayout(device, *group, name));
    }
    if (!p.layout.IsValid()) {
        const PushConstantRange push{.stages = ShaderStageMask::Compute, .size = pushBytes};
        DUCT_TRY_ASSIGN(p.layout, device.CreatePipelineLayout(
                                      {.bindGroupLayouts = {&p.group, 1},
                                       .pushConstantRanges = {&push, pushBytes != 0 ? 1U : 0U},
                                       .debugName = name}));
    }
    if (!p.shader.IsValid()) {
        DUCT_TRY_ASSIGN(p.shader, LoadShaderModule(device, package, name));
    }
    DUCT_TRY_ASSIGN(p.pipeline, device.CreateComputePipeline({.computeShader = p.shader,
                                                              .pipelineLayout = p.layout,
                                                              .debugName = name}));
    return Result<void>::Ok();
}

auto CameraMediumPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library,
                              bool aerial) -> Result<void> {
    gpu_ = &gpu;
    DUCT_TRY(EnsureProgram(composite_, library, "scene_renderer.atmosphere_composite", 0));
    if (aerial)
        DUCT_TRY(EnsureProgram(aerial_, library, "scene_renderer.atmosphere_aerial",
                               sizeof(AerialParameters)));
    const SamplerDesc clamp{.addressU = AddressMode::ClampToEdge,
                            .addressV = AddressMode::ClampToEdge,
                            .addressW = AddressMode::ClampToEdge};
    if (!nearest_.IsValid()) {
        DUCT_TRY_ASSIGN(nearest_, gpu.AcquireSampler(clamp));
    }
    if (!linear_.IsValid()) {
        auto linear = clamp;
        linear.minFilter = linear.magFilter = FilterMode::Linear;
        DUCT_TRY_ASSIGN(linear_, gpu.AcquireSampler(linear));
    }
    return Result<void>::Ok();
}

auto CameraMediumPass::Group(BindGroupHandle& group, const Program& p, const char* name)
    -> Result<void> {
    if (!group.IsValid()) {
        DUCT_TRY_ASSIGN(
            group, gpu_->AllocateBindGroup({.layout = p.group,
                                            .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                            .debugName = name}));
    }
    return Result<void>::Ok();
}

auto CameraMediumPass::AppendAerial(fg::Builder& graph, MediumView& view,
                                    FrameResourceContext frame, const render::OutputId& output,
                                    const AerialParameters& parameters, const PhysicalSkyReads& sky)
    -> Result<void> {
    const bool initialized = view.submitted.has_value();
    const auto backend = gpu_->GetDevice().GetBackend();
    const auto state = initialized                 ? ResourceState::ShaderRead
                       : backend == Backend::D3D12 ? ResourceState::Common
                                                   : ResourceState::Undefined;
    constexpr const char* kNames[]{"Aerial Radiance", "Aerial Optical Depth"};
    constexpr const char* kDebugNames[]{"camera_medium_aerial_radiance",
                                        "camera_medium_aerial_optical_depth"};
    for (unsigned i = 0; i < 2; ++i) {
        if (!view.aerial[i].IsValid()) {
            DUCT_TRY_ASSIGN(view.aerial[i], gpu_->CreateTexture({.width = kWidth,
                                                                 .height = kHeight,
                                                                 .format = kHdr,
                                                                 .usage = kAerialUsage,
                                                                 .debugName = kDebugNames[i]}));
        }
        view.frame.aerial[i] = graph.ImportTexture(
            kNames[i], view.aerial[i],
            {.width = kWidth,
             .height = kHeight,
             .usage = kAerialUsage,
             .format = kHdr,
             .initialState = state,
             .discardContentsBeforeFirstWrite = state == ResourceState::Undefined,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = kAerialReaders,
             .finalShaderReadStages = kAerialReaders});
    }
    if (view.submitted == parameters)
        return Result<void>::Ok();
    if (view.slots.size() < frame.framesInFlight)
        view.slots.resize(frame.framesInFlight);
    auto& group = view.slots[frame.frameSlot].compute;
    DUCT_TRY(Group(group, aerial_, "camera_medium_aerial"));
    const std::array writes{Sample(group, 0, sky.opticsTextures[0], linear_),
                            Sample(group, 1, sky.opticsTextures[1], linear_),
                            Store(group, 2, view.aerial[0]), Store(group, 3, view.aerial[1])};
    DUCT_TRY(gpu_->UpdateBindGroup(writes));
    DUCT_TRY(graph.BeginPass(
        "atmosphere_aerial/" + output.value, fg::PassType::Compute,
        [this, group, parameters](fg::ExecuteContext& context) -> Result<void> {
            auto& commands = context.commandList;
            DUCT_TRY(commands.SetComputePipeline(aerial_.pipeline));
            DUCT_TRY(commands.SetComputeBindGroup(0, aerial_.layout, group));
            DUCT_TRY(commands.PushConstants(aerial_.layout, ShaderStageMask::Compute, 0,
                                            std::as_bytes(std::span{&parameters, 1})));
            return commands.Dispatch(4, 4, 1);
        },
        {.displayName = "Aerial perspective atlas"}));
    for (const auto lut : sky.opticsResources)
        DUCT_TRY(graph.Read(lut, ResourceState::ShaderRead, kCompute, kGraphics));
    for (const auto atlas : view.frame.aerial)
        DUCT_TRY(graph.Write(atlas, ResourceState::ShaderWrite, kCompute, kGraphics));
    view.recorded = parameters;
    return Result<void>::Ok();
}

auto CameraMediumPass::AppendComposite(fg::Builder& graph, MediumView& view,
                                       FrameResourceContext frame, const render::OutputId& output,
                                       render::Extent2D extent) -> Result<void> {
    auto& resources = view.frame;
    DUCT_TRY_ASSIGN(
        resources.composed,
        graph.CreateTexture({.width = extent.width,
                             .height = extent.height,
                             .usage = TextureUsage::Storage | TextureUsage::ColorAttachment |
                                      TextureUsage::Sampled | TextureUsage::TransferSrc,
                             .format = kHdr,
                             .debugName = "AtmosphereColor"}));
    DUCT_TRY(graph.BeginPass(
        "atmosphere_composite/" + output.value, fg::PassType::Compute,
        [this, &view, slot = frame.frameSlot, extent](fg::ExecuteContext& context) -> Result<void> {
            auto& commands = context.commandList;
            DUCT_TRY(commands.SetComputePipeline(composite_.pipeline));
            DUCT_TRY(
                commands.SetComputeBindGroup(0, composite_.layout, view.slots[slot].composite));
            return commands.Dispatch((extent.width + 7) / 8, (extent.height + 7) / 8, 1);
        },
        {.displayName = "Atmosphere composite"}));
    for (const auto input : {resources.color, resources.depth, resources.normal})
        DUCT_TRY(graph.Read(input, ResourceState::ShaderRead, kCompute, kGraphics));
    DUCT_TRY(resources.ReadAerial(graph, kCompute));
    return graph.Write(resources.composed, ResourceState::ShaderWrite, kCompute, kGraphics);
}

auto CameraMediumPass::AerialBindings(const MediumView& view) const
    -> std::array<CombinedImageSamplerBinding, 2> {
    if (view.frame.aerial[0] == fg::kInvalidResourceHandle)
        return {{{view.zero, linear_}, {view.zero, linear_}}};
    return {{{view.aerial[0], linear_}, {view.aerial[1], linear_}}};
}

auto CameraMediumPass::BindComposite(const fg::Physicalization& graph, MediumView& view,
                                     FrameResourceContext frame, BufferBinding uniforms)
    -> Result<void> {
    if (view.slots.size() < frame.framesInFlight)
        view.slots.resize(frame.framesInFlight);
    auto& group = view.slots[frame.frameSlot].composite;
    DUCT_TRY(Group(group, composite_, "camera_medium_composite"));
    const auto& r = view.frame;
    const auto aerial = AerialBindings(view);
    const auto& textures = graph.textureHandles;
    const std::array writes{
        BindGroupWrite{.bindGroup = group,
                       .binding = 0,
                       .type = BindingType::UniformBuffer,
                       .buffer = uniforms},
        Sample(group, 1, textures.at(r.color), nearest_),
        Sample(group, 2, textures.at(r.depth), nearest_),
        Sample(group, 3, textures.at(r.normal), nearest_),
        Sample(group, 4, aerial[0].texture, aerial[0].sampler),
        Sample(group, 5, aerial[1].texture, aerial[1].sampler),
        Store(group, 6, textures.at(r.composed)),
    };
    return gpu_->UpdateBindGroup(writes);
}

auto CameraMediumPass::RetireView(MediumView& view, GpuRetirementToken token) -> Result<void> {
    for (auto& slot : view.slots) {
        for (auto* group : {&slot.compute, &slot.composite}) {
            if (group->IsValid())
                DUCT_TRY(gpu_->RetireBindGroup(*group, token));
            group->Reset();
        }
    }
    for (auto& atlas : view.aerial) {
        if (atlas.IsValid())
            DUCT_TRY(gpu_->RetireTexture(atlas, token));
        atlas.Reset();
    }
    view = {};
    return Result<void>::Ok();
}

auto CameraMediumPass::Destroy(GpuRetirementToken token) -> Result<void> {
    auto& device = gpu_->GetDevice();
    for (auto* sampler : {&linear_, &nearest_}) {
        if (sampler->IsValid())
            DUCT_TRY(gpu_->ReleaseSampler(*sampler, token));
        sampler->Reset();
    }
    for (auto* pass : {&composite_, &aerial_}) {
        if (pass->pipeline.IsValid())
            device.DestroyComputePipeline(pass->pipeline);
        if (pass->layout.IsValid())
            device.DestroyPipelineLayout(pass->layout);
        if (pass->group.IsValid())
            device.DestroyBindGroupLayout(pass->group);
        if (pass->shader.IsValid())
            device.DestroyShaderModule(pass->shader);
        *pass = {};
    }
    gpu_ = nullptr;
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
