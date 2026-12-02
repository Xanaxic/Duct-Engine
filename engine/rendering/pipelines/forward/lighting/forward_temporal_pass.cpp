#include "engine/rendering/pipelines/forward/forward_temporal_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_gtao_pass.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <bit>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {
namespace {
namespace fg = frame_graph;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kQueue = fg::FrameQueueIntent::Graphics;
constexpr auto kStorageImage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
constexpr auto kMotionUsage = kStorageImage | rhi::TextureUsage::ColorAttachment;
constexpr auto kMotionFormat = rhi::Format::R16G16_SFloat;
constexpr auto kTransformUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;

struct CameraUniforms {
    math::float4x4 currentInverse, previous;
    std::array<std::uint32_t, 4> extentFlags;
    math::float4 jitterUv;
    math::float4 cameraDelta;
};
struct DynamicUniforms {
    math::float4x4 render, current, previous;
};
struct AoUniforms {
    math::float4x4 currentInverse;
    math::float4 previousViewZ;
    std::array<std::uint32_t, 4> extentFlags;
    math::float4 jitterDeltaUv;
};
static_assert(sizeof(CameraUniforms) == 176 && sizeof(DynamicUniforms) == 192 &&
              sizeof(AoUniforms) == 112);

auto Workgroups(std::uint32_t extent) -> std::uint32_t {
    return extent / 8 + (extent % 8 != 0);
}

auto HistoryImages(GtaoHistory& history, std::uint32_t index)
    -> std::array<rhi::TextureHandle*, 2> {
    return {&history.ao[index], &history.depth[index]};
}

auto RetireHistory(gpu_runtime::Runtime& gpu, GtaoHistory& history, rhi::GpuRetirementToken token)
    -> Result<void> {
    for (std::uint32_t i = 0; i < 2; ++i)
        for (auto* handle : HistoryImages(history, i)) {
            if (handle->IsValid())
                DUCT_TRY(gpu.RetireTexture(*handle, token));
            handle->Reset();
        }
    history = {};
    return Result<void>::Ok();
}

auto PrepareBinding(gpu_runtime::Runtime& gpu, TemporalBinding& binding,
                    rhi::BindGroupLayoutHandle layout, std::span<const std::byte> data,
                    gpu_runtime::DescriptorKind kind, const char* name) -> Result<void> {
    auto& device = gpu.GetDevice();
    if (!binding.uniforms.IsValid()) {
        DUCT_TRY_ASSIGN(binding.uniforms,
                        gpu.CreateBuffer({.size = AlignUniformBindingRange(device, data.size()),
                                          .usage = rhi::BufferUsage::Uniform,
                                          .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                          .debugName = name}));
    }
    if (!binding.group.IsValid()) {
        DUCT_TRY_ASSIGN(binding.group,
                        gpu.AllocateBindGroup({.layout = layout, .kind = kind, .debugName = name}));
    }
    return device.WriteBuffer(binding.uniforms, 0, data);
}

auto UniformWrite(rhi::Device& device, const TemporalBinding& binding, std::size_t bytes)
    -> rhi::BindGroupWrite {
    return {
        .bindGroup = binding.group,
        .binding = 0,
        .type = rhi::BindingType::UniformBuffer,
        .buffer = {.buffer = binding.uniforms, .range = AlignUniformBindingRange(device, bytes)}};
}

template <std::size_t N, std::size_t Reads>
auto BindImages(gpu_runtime::Runtime& gpu, fg::ExecuteContext& ctx, const TemporalBinding& binding,
                std::size_t uniformBytes, const std::array<fg::ResourceHandle, N>& resources,
                const std::array<rhi::SamplerHandle, Reads>& samplers,
                std::array<rhi::TextureHandle, N>& bound) -> Result<void> {
    std::array<rhi::TextureHandle, N> textures{};
    for (std::size_t i = 0; i < N; ++i) {
        DUCT_TRY_ASSIGN(textures[i],
                        ctx.ResolveTexture(resources[i], i < Reads ? fg::FrameAccessIntent::Read
                                                                   : fg::FrameAccessIntent::Write));
    }
    if (textures == bound)
        return Result<void>::Ok();

    std::array<rhi::BindGroupWrite, N + 1> writes{};
    writes[0] = UniformWrite(gpu.GetDevice(), binding, uniformBytes);
    for (std::uint32_t i = 0; i < N; ++i) {
        auto& write = writes[i + 1];
        write.bindGroup = binding.group;
        write.binding = i + 1;
        if (i < Reads) {
            write.type = rhi::BindingType::CombinedImageSampler;
            write.image = {textures[i], samplers[i]};
        } else {
            write.type = rhi::BindingType::StorageTexture;
            write.storageTexture.texture = textures[i];
        }
    }
    DUCT_TRY(gpu.UpdateBindGroup(writes));
    bound = textures;
    return Result<void>::Ok();
}

auto RetireBinding(gpu_runtime::Runtime& gpu, TemporalBinding& binding,
                   rhi::GpuRetirementToken token) -> Result<void> {
    if (binding.group.IsValid()) {
        DUCT_TRY(gpu.RetireBindGroup(binding.group, token));
        binding.group.Reset();
    }
    if (binding.uniforms.IsValid()) {
        DUCT_TRY(gpu.RetireBuffer(binding.uniforms, token));
        binding.uniforms.Reset();
    }
    return Result<void>::Ok();
}

auto ReleaseToken(rhi::Device& device, std::optional<rhi::GpuRetirementToken> lastUse)
    -> Result<rhi::GpuRetirementToken> {
    if (lastUse)
        return Result<rhi::GpuRetirementToken>::Ok(*lastUse);
    return device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "temporal_resize");
}

auto PipelineIndex(const TemporalView::MovingDraw& draw, bool lightmapped) -> std::size_t {
    return 8 * std::size_t(lightmapped) + 4 * std::size_t(draw.masked) +
           2 * std::size_t(draw.draw->doubleSided) + std::size_t(draw.draw->reflected);
}
} // namespace

auto TemporalPass::ComputeProgram::Ensure(rhi::Device& device, const shader::Library& shaders,
                                          const char* name) -> Result<void> {
    if (pipeline.IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(
        const auto package,
        shaders.FindVariantStage({.shader = {name}, .variant = "default", .entryPoint = {"main"}},
                                 shader::Stage::Compute, device.GetBackend()));
    const auto descriptor = shader::BuildPipelineLayoutDescriptor(package.reflection);
    DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(descriptor, "PostprocessInput"));
    if (!bindings.IsValid()) {
        DUCT_TRY_ASSIGN(bindings, CreateBindGroupLayout(device, *group, name));
    }
    if (!layout.IsValid()) {
        DUCT_TRY_ASSIGN(layout, device.CreatePipelineLayout(
                                    {.bindGroupLayouts = {&bindings, 1}, .debugName = name}));
    }
    if (!shader.IsValid()) {
        DUCT_TRY_ASSIGN(shader, LoadShaderModule(device, package, name));
    }
    DUCT_TRY_ASSIGN(pipeline,
                    device.CreateComputePipeline(
                        {.computeShader = shader, .pipelineLayout = layout, .debugName = name}));
    return Result<void>::Ok();
}

void TemporalPass::ComputeProgram::Destroy(rhi::Device& device) noexcept {
    if (pipeline.IsValid())
        device.DestroyComputePipeline(pipeline);
    if (layout.IsValid())
        device.DestroyPipelineLayout(layout);
    if (bindings.IsValid())
        device.DestroyBindGroupLayout(bindings);
    if (shader.IsValid())
        device.DestroyShaderModule(shader);
    *this = {};
}

auto TemporalPass::EnsureSamplers(gpu_runtime::Runtime& gpu, bool linear) -> Result<void> {
    rhi::SamplerDesc desc{.addressU = rhi::AddressMode::ClampToEdge,
                          .addressV = rhi::AddressMode::ClampToEdge,
                          .addressW = rhi::AddressMode::ClampToEdge,
                          .debugName = "temporal_point"};
    if (!point_.IsValid()) {
        DUCT_TRY_ASSIGN(point_, gpu.AcquireSampler(desc));
    }
    if (linear && !linear_.IsValid()) {
        desc.minFilter = desc.magFilter = rhi::FilterMode::Linear;
        desc.debugName = "temporal_linear";
        DUCT_TRY_ASSIGN(linear_, gpu.AcquireSampler(desc));
    }
    return Result<void>::Ok();
}

auto TemporalPass::PrepareMotion(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                 TemporalView& view, const TemporalViewSample& sample,
                                 const math::float4x4& renderViewProjection,
                                 const math::float4x4& inverseRenderViewProjection, bool cameraCut,
                                 const GeometryDraws& geometry) -> Result<void> {
    view.frame = {.prepared = true};
    if (cameraCut) {
        view.committed.valid = false;
        view.prevEntityTransforms.clear();
    }
    view.pending = sample;
    view.draws.clear();
    view.transforms.clear();
    view.currEntityTransforms.clear();
    if (!sample.valid)
        return Result<void>::Ok();

    auto& device = gpu.GetDevice();
    if (!camera_.pipeline.IsValid()) {
        DUCT_TRY(rhi::ValidateTextureFormatSupport(
            {.format = kMotionFormat, .usage = kMotionUsage, .debugName = "SceneMotion"},
            device.QueryTextureFormatSupport(kMotionFormat)));
        DUCT_TRY(camera_.Ensure(device, shaders, "scene_renderer.motion_camera"));
    }
    DUCT_TRY(EnsureSamplers(gpu, false));
    view.frame.renderViewProjection = renderViewProjection;
    view.frame.inverseRenderViewProjection = inverseRenderViewProjection;
    const auto& last = view.committed;
    view.frame.motionHistory =
        last.valid && last.key == sample.key && SameTemporalExtent(last.extent, sample.extent);
    const auto& history = view.history;
    view.frame.aoHistory = view.frame.motionHistory &&
                           SameTemporalExtent(history.extent, sample.extent) &&
                           history.produced[history.read].value != 0;
    const auto gather = [&](const auto& draws, bool masked) {
        for (const auto& draw : draws) {
            if (draw.entity.IsNull())
                continue;
            view.currEntityTransforms.try_emplace(draw.entity, draw.model);
            if (!view.frame.motionHistory)
                continue;
            const auto previous = view.prevEntityTransforms.find(draw.entity);
            if (previous != view.prevEntityTransforms.end() && previous->second != draw.model) {
                view.draws.push_back({&draw, masked});
                view.transforms.push_back({draw.model, previous->second});
            }
        }
    };
    gather(geometry.opaque, false);
    gather(geometry.alphaTest, true);
    return Result<void>::Ok();
}

auto TemporalPass::PrepareDraws(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                TemporalView& view, rhi::Format depth,
                                rhi::BindGroupLayoutHandle material, bool lightmapped,
                                std::optional<rhi::GpuRetirementToken> lastUse) -> Result<void> {
    auto& device = gpu.GetDevice();
    constexpr auto vertex = rhi::ShaderStageMask::Vertex;
    if (!motionBindings_.IsValid()) {
        constexpr std::array bindings{
            rhi::BindGroupLayoutEntry{
                .binding = 0, .type = rhi::BindingType::UniformBuffer, .stages = vertex},
            rhi::BindGroupLayoutEntry{
                .binding = 1, .type = rhi::BindingType::ReadOnlyStorageBuffer, .stages = vertex}};
        DUCT_TRY_ASSIGN(
            motionBindings_,
            device.CreateBindGroupLayout({.bindings = bindings, .debugName = "dynamic_motion"}));
    }
    if (!motionLayout_.IsValid()) {
        const std::array layouts{motionBindings_, material};
        constexpr rhi::PushConstantRange push{.stages = vertex, .size = 16};
        DUCT_TRY_ASSIGN(motionLayout_,
                        device.CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                     .pushConstantRanges = {&push, 1},
                                                     .debugName = "dynamic_motion"}));
    }
    const auto load = [&](const char* variant, shader::Stage stage) -> Result<rhi::ShaderHandle> {
        DUCT_TRY_ASSIGN(const auto package,
                        shaders.FindVariantStage({.shader = {"scene_renderer.motion_dynamic"},
                                                  .variant = variant,
                                                  .entryPoint = {"main"}},
                                                 stage, device.GetBackend()));
        return LoadShaderModule(device, package, "dynamic_motion");
    };
    constexpr std::array vertexVariants{"standard", "masked", "lightmapped", "lightmapped_masked"};
    for (const auto& moving : view.draws) {
        auto& pso = motionPsos_[PipelineIndex(moving, lightmapped)];
        if (pso.IsValid())
            continue;
        const auto vertexVariant = 2 * std::size_t(lightmapped) + std::size_t(moving.masked);
        auto& vert = motionVs_[vertexVariant];
        if (!vert.IsValid()) {
            DUCT_TRY_ASSIGN(vert, load(vertexVariants[vertexVariant], shader::Stage::Vertex));
        }
        auto& frag = motionFs_[moving.masked];
        if (!frag.IsValid()) {
            DUCT_TRY_ASSIGN(frag,
                            load(moving.masked ? "masked" : "opaque", shader::Stage::Fragment));
        }
        constexpr std::array attributes{
            rhi::VertexAttributeDesc{.location = 0,
                                     .format = rhi::VertexFormat::Float32x3,
                                     .offset = offsetof(resource::StaticMeshVertex, position)},
            rhi::VertexAttributeDesc{.location = 1,
                                     .format = rhi::VertexFormat::Float32x2,
                                     .offset = offsetof(resource::StaticMeshVertex, texCoord0)},
            rhi::VertexAttributeDesc{.location = 2,
                                     .format = rhi::VertexFormat::Float32x2,
                                     .offset = offsetof(resource::StaticMeshVertex, texCoord1)},
            rhi::VertexAttributeDesc{.location = 3,
                                     .format = rhi::VertexFormat::Float32x4,
                                     .offset = offsetof(resource::StaticMeshVertex, color)}};
        const rhi::VertexBufferLayoutDesc input{
            .binding = 0,
            .stride = sizeof(resource::StaticMeshVertex),
            .attributes = std::span{attributes}.first(moving.masked ? attributes.size() : 1)};
        rhi::GraphicsPipelineDesc desc;
        desc.vertexShader = vert;
        desc.fragmentShader = frag;
        desc.pipelineLayout = motionLayout_;
        const std::array inputs{input, MaterialSelectorInput(4)};
        desc.vertexBuffers = std::span{inputs}.first(moving.masked ? 2 : 1);
        desc.colorAttachmentFormat = kMotionFormat;
        desc.depthStencil.depthTestEnable = true;
        desc.depthStencil.depthWriteEnable = false;
        desc.depthStencil.depthCompareOp = rhi::CompareOp::Equal;
        desc.depthStencil.depthAttachmentFormat = depth;
        desc.cullMode = moving.draw->doubleSided ? rhi::CullMode::None : rhi::CullMode::Back;
        desc.frontFace =
            moving.draw->reflected ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise;
        desc.debugName = "dynamic_motion";
        DUCT_TRY_ASSIGN(pso, device.CreateGraphicsPipeline(desc));
    }
    auto& slot = *view.frame.slot;
    const auto capacity = std::bit_ceil(view.transforms.size());
    const auto bytes = sizeof(MotionTransform) * capacity;
    if (bytes > device.GetFeatureProfile().limits.maxStorageBufferRange)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Motion transform storage exceeds device limit",
                                 ErrorSubsystem::Rendering);
    if (slot.capacity < capacity) {
        if (slot.transforms.IsValid() || slot.staging.IsValid()) {
            DUCT_TRY_ASSIGN(auto token, ReleaseToken(device, lastUse));
            if (slot.transforms.IsValid()) {
                DUCT_TRY(gpu.RetireBuffer(slot.transforms, token));
                slot.transforms.Reset();
            }
            if (slot.staging.IsValid()) {
                DUCT_TRY(gpu.RetireBuffer(slot.staging, token));
                slot.staging.Reset();
            }
        }
        slot.capacity = capacity;
        slot.transformsRead = false;
    }
    const auto allocationBytes = sizeof(MotionTransform) * slot.capacity;
    if (!slot.staging.IsValid()) {
        DUCT_TRY_ASSIGN(slot.staging, gpu.CreateBuffer({.size = allocationBytes,
                                                        .usage = rhi::BufferUsage::TransferSrc,
                                                        .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                        .debugName = "motion_transforms_upload"}));
    }
    if (!slot.transforms.IsValid()) {
        DUCT_TRY_ASSIGN(slot.transforms, gpu.CreateBuffer({.size = allocationBytes,
                                                           .usage = kTransformUsage,
                                                           .debugName = "motion_transforms"}));
    }
    DUCT_TRY(device.WriteBuffer(slot.staging, 0, std::as_bytes(std::span{view.transforms})));
    const DynamicUniforms uniforms{view.frame.renderViewProjection,
                                   view.pending.unjitteredViewProjection,
                                   view.committed.unjitteredViewProjection};
    DUCT_TRY(PrepareBinding(gpu, slot.dynamic, motionBindings_,
                            std::as_bytes(std::span{&uniforms, 1}),
                            gpu_runtime::DescriptorKind::UniformBuffer, "dynamic_motion"));
    if (slot.boundTransforms != slot.transforms) {
        const std::array writes{UniformWrite(device, slot.dynamic, sizeof(uniforms)),
                                rhi::BindGroupWrite{.bindGroup = slot.dynamic.group,
                                                    .binding = 1,
                                                    .type = rhi::BindingType::ReadOnlyStorageBuffer,
                                                    .buffer = {.buffer = slot.transforms,
                                                               .range = allocationBytes,
                                                               .stride = sizeof(MotionTransform)}}};
        DUCT_TRY(gpu.UpdateBindGroup(writes));
        slot.boundTransforms = slot.transforms;
    }
    return Result<void>::Ok();
}

auto TemporalPass::RecordMotion(rhi::CommandList& commands, const TemporalView& view,
                                bool lightmapped, rhi::BindGroupHandle materials,
                                rhi::BufferHandle selector) const -> Result<void> {
    rhi::PipelineHandle bound;
    for (std::uint32_t i = 0; i < view.draws.size(); ++i) {
        const auto& moving = view.draws[i];
        const auto& draw = *moving.draw;
        const auto pso = motionPsos_[PipelineIndex(moving, lightmapped)];
        if (pso != bound) {
            DUCT_TRY(commands.SetPipeline(pso));
            DUCT_TRY(commands.SetBindGroup(0, motionLayout_, view.frame.slot->dynamic.group));
            if (moving.masked)
                DUCT_TRY(commands.SetBindGroup(1, motionLayout_, materials));
            bound = pso;
        }
        if (moving.masked)
            DUCT_TRY(BindMaterialSelector(commands, selector, draw));
        const std::array index{i, 0U, 0U, 0U};
        DUCT_TRY(commands.PushConstants(motionLayout_, rhi::ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{index})));
        DUCT_TRY(commands.SetVertexBuffer(draw.vertexBuffer));
        DUCT_TRY(commands.SetIndexBuffer(draw.indexBuffer));
        DUCT_TRY(commands.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset));
    }
    return Result<void>::Ok();
}

auto TemporalPass::AppendMotion(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                fg::Builder& graph, TemporalView& view,
                                rhi::FrameResourceContext frameSlot, fg::ResourceHandle depth,
                                rhi::Format depthFormat, rhi::BindGroupLayoutHandle material,
                                bool lightmapped, fg::ResourceHandle indexedRecords,
                                const GeometryDraws& geometry, std::string_view output,
                                std::optional<rhi::GpuRetirementToken> lastUse) -> Result<void> {
    if (!view.pending.valid)
        return Result<void>::Ok();
    const std::string suffix = "/" + std::string(output);
    const auto [width, height] = view.pending.extent;
    if (view.slots.size() < frameSlot.framesInFlight)
        view.slots.resize(frameSlot.framesInFlight);
    view.frame.slot = &view.slots[frameSlot.frameSlot];
    auto& slot = *view.frame.slot;
    const auto& current = view.pending.unjitteredViewProjection;
    const auto& previous = view.committed.unjitteredViewProjection;
    // The first three columns project directions (w=0): translation changes only column 3.
    const bool stationarySky = std::equal(&current.m[0][0], &current.m[0][0] + 4, previous.m[0]) &&
                               std::equal(&current.m[1][0], &current.m[1][0] + 4, previous.m[1]) &&
                               std::equal(&current.m[2][0], &current.m[2][0] + 4, previous.m[2]);
    const auto cameraDelta = view.pending.cameraPosition - view.committed.cameraPosition;
    const CameraUniforms uniforms{
        view.frame.inverseRenderViewProjection,
        previous,
        {width, height, view.frame.motionHistory ? 1U : 0U, stationarySky ? 1U : 0U},
        {view.pending.jitterUv.x, view.pending.jitterUv.y, 0, 0},
        {cameraDelta.x, cameraDelta.y, cameraDelta.z, 0}};
    DUCT_TRY(PrepareBinding(gpu, slot.camera, camera_.bindings,
                            std::as_bytes(std::span{&uniforms, 1}),
                            gpu_runtime::DescriptorKind::StorageTexture, "motion_camera"));
    DUCT_TRY_ASSIGN(view.frame.motion, graph.CreateTexture({.width = width,
                                                            .height = height,
                                                            .usage = kMotionUsage,
                                                            .format = kMotionFormat,
                                                            .debugName = "SceneMotion"}));
    const std::array cameraImages{depth, view.frame.motion};
    DUCT_TRY(graph.BeginPass(
        "motion_camera" + suffix, fg::PassType::Compute,
        [this, &gpu, &slot, cameraImages, width, height](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY(BindImages(gpu, ctx, slot.camera, sizeof(CameraUniforms), cameraImages,
                                std::array{point_}, slot.cameraTextures));
            auto& commands = ctx.commandList;
            DUCT_TRY(commands.SetComputePipeline(camera_.pipeline));
            DUCT_TRY(commands.SetComputeBindGroup(0, camera_.layout, slot.camera.group));
            return commands.Dispatch(Workgroups(width), Workgroups(height), 1);
        },
        {.displayName = "Motion camera"}));
    DUCT_TRY(graph.Read(depth, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    DUCT_TRY(graph.Write(view.frame.motion, rhi::ResourceState::ShaderWrite, kCompute, kQueue));
    if (view.draws.empty())
        return Result<void>::Ok();

    DUCT_TRY(PrepareDraws(gpu, shaders, view, depthFormat, material, lightmapped, lastUse));
    const auto bytes = sizeof(MotionTransform) * view.transforms.size();
    const auto source =
        graph.ImportBuffer("MotionTransformUpload", slot.staging,
                           {.sizeBytes = sizeof(MotionTransform) * slot.capacity,
                            .usage = rhi::BufferUsage::TransferSrc,
                            .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                            .initialState = rhi::ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto transforms =
        graph.ImportBuffer("MotionTransforms", slot.transforms,
                           {.sizeBytes = sizeof(MotionTransform) * slot.capacity,
                            .usage = kTransformUsage,
                            .initialState = slot.transformsRead ? rhi::ResourceState::ShaderRead
                                                                : rhi::ResourceState::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    DUCT_TRY(graph.BeginPass("upload_motion_transforms" + suffix, fg::PassType::Copy,
                             [&slot, bytes](fg::ExecuteContext& ctx) {
                                 return ctx.commandList.CopyBufferRegion(slot.staging, 0,
                                                                         slot.transforms, 0, bytes);
                             },
                             {.displayName = "Motion transform upload"}));
    DUCT_TRY(
        graph.Read(source, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer, kQueue));
    DUCT_TRY(graph.Write(transforms, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                         kQueue));
    DUCT_TRY(graph.BeginPass(
        "motion_dynamic" + suffix, fg::PassType::Graphics,
        [this, &view, &geometry, depth, depthFormat, width, height, lightmapped,
         selector = gpu.IndexedSelectorBuffer()](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(const auto motion,
                            ctx.ResolveTexture(view.frame.motion, fg::FrameAccessIntent::Write));
            DUCT_TRY_ASSIGN(const auto depthTexture,
                            ctx.ResolveTexture(depth, fg::FrameAccessIntent::Read));
            rhi::RenderingInfo info;
            info.renderWidth = width;
            info.renderHeight = height;
            info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            info.colorAttachment.target.texture = motion;
            info.colorAttachment.format = kMotionFormat;
            info.colorAttachment.loadOp = rhi::LoadOp::Load;
            info.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
            info.hasDepth = true;
            info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            info.depthAttachment.target.texture = depthTexture;
            info.depthAttachment.format = depthFormat;
            info.depthAttachment.loadOp = rhi::LoadOp::Load;
            info.depthAttachment.storeOp = rhi::StoreOp::None;
            info.depthAttachment.finalState = rhi::ResourceState::DepthRead;
            auto& commands = ctx.commandList;
            DUCT_TRY(commands.BeginRendering(info));
            auto draw = [&]() -> Result<void> {
                DUCT_TRY(commands.SetViewport({0, 0, float(width), float(height), 0, 1}));
                DUCT_TRY(commands.SetScissor({0, 0, width, height}));
                return RecordMotion(commands, view, lightmapped, geometry.indexedMaterials,
                                    selector);
            }();
            auto end = commands.EndRendering();
            if (draw.IsErr() && end.IsErr())
                return Result<void>::Err(
                    std::move(draw).TakeError().WithRelated(std::move(end).TakeError()));
            return draw.IsErr() ? std::move(draw) : std::move(end);
        },
        {.displayName = "Motion dynamic"}));
    DUCT_TRY(graph.Read(transforms, rhi::ResourceState::ShaderRead,
                        fg::FrameAccessStage::VertexShader, kQueue));
    if (std::ranges::any_of(view.draws, [](const auto& draw) { return draw.masked; }))
        DUCT_TRY(graph.Read(indexedRecords, rhi::ResourceState::ShaderRead,
                            fg::FrameAccessStage::FragmentShader, kQueue));
    DUCT_TRY(graph.SetColorAttachment(view.frame.motion, rhi::LoadOp::Load, rhi::StoreOp::Store));
    return graph.SetDepthReadAttachment(depth, rhi::LoadOp::Load, rhi::StoreOp::None);
}

auto TemporalPass::AppendAo(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                            fg::Builder& graph, TemporalView& view, const GtaoFrame& spatial,
                            std::string_view output, std::optional<rhi::GpuRetirementToken> lastUse)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    DUCT_TRY(ao_.Ensure(device, shaders, "scene_renderer.gtao_temporal"));
    DUCT_TRY(EnsureSamplers(gpu, true));
    const auto extent = view.pending.extent;
    const auto [width, height] = extent;
    auto& frame = view.frame;
    frame.replacement = !SameTemporalExtent(view.history.extent, extent);
    auto& history = frame.replacement ? view.replacement : view.history;
    if (!SameTemporalExtent(history.extent, extent)) {
        if (history.ao[0].IsValid()) {
            DUCT_TRY_ASSIGN(auto token, ReleaseToken(device, lastUse));
            DUCT_TRY(RetireHistory(gpu, history, token));
        }
        history.extent = extent;
    }
    constexpr std::array formats{rhi::Format::R8_UNorm, rhi::Format::R32_SFloat};
    constexpr std::array names{"gtao_ao_history", "gtao_depth_history"};
    for (std::uint32_t i = 0; i < 2; ++i) {
        const auto images = HistoryImages(history, i);
        for (std::size_t j = 0; j < images.size(); ++j) {
            if (!images[j]->IsValid()) {
                DUCT_TRY_ASSIGN(*images[j], gpu.CreateTexture({.width = width,
                                                               .height = height,
                                                               .format = formats[j],
                                                               .usage = kStorageImage,
                                                               .debugName = names[j]}));
            }
        }
    }
    frame.write = history.read ^ 1U;
    const auto newHistoryState = device.GetBackend() == rhi::Backend::D3D12
                                     ? rhi::ResourceState::Common
                                     : rhi::ResourceState::Undefined;
    const auto import = [&](std::uint32_t index) {
        std::array<fg::ResourceHandle, 2> result{};
        const auto images = HistoryImages(history, index);
        const auto serial = history.produced[index].value;
        for (std::size_t i = 0; i < images.size(); ++i) {
            result[i] = graph.ImportHistoryTexture(
                names[i], *images[i],
                {.width = width,
                 .height = height,
                 .usage = kStorageImage,
                 .format = formats[i],
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                 .initialShaderReadStages = rhi::ShaderStageMask::Compute,
                 .finalShaderReadStages = rhi::ShaderStageMask::Compute},
                {.initialized = serial != 0,
                 .initialState = serial != 0 ? rhi::ResourceState::ShaderRead : newHistoryState,
                 .lastProducedFrameSerial = serial});
        }
        return result;
    };
    frame.previous =
        frame.aoHistory ? import(history.read) : std::array{spatial.output, spatial.workingDepth};
    frame.next = import(frame.write);
    const auto& m = view.committed.view.m;
    const auto jitterDelta = view.committed.jitterUv - view.pending.jitterUv;
    const AoUniforms uniforms{frame.inverseRenderViewProjection,
                              {-m[0][2], -m[1][2], -m[2][2], -m[3][2]},
                              {width, height, frame.aoHistory ? 1U : 0U, 0U},
                              {jitterDelta.x, jitterDelta.y, 0, 0}};
    auto& slot = *frame.slot;
    DUCT_TRY(PrepareBinding(gpu, slot.ao, ao_.bindings, std::as_bytes(std::span{&uniforms, 1}),
                            gpu_runtime::DescriptorKind::StorageTexture, "gtao_temporal"));
    DUCT_TRY_ASSIGN(frame.ao, graph.CreateTexture({.width = width,
                                                   .height = height,
                                                   .usage = kStorageImage,
                                                   .format = rhi::Format::R8_UNorm,
                                                   .debugName = "SceneGTAO"}));
    const std::array aoImages{
        spatial.output,    frame.motion,      spatial.normal, spatial.depth, spatial.workingDepth,
        frame.previous[0], frame.previous[1], frame.ao,       frame.next[0], frame.next[1]};
    DUCT_TRY(graph.BeginPass(
        "gtao_temporal/" + std::string(output), fg::PassType::Compute,
        [this, &gpu, &slot, aoImages, width, height](fg::ExecuteContext& ctx) -> Result<void> {
            const std::array samplers{point_, point_, point_, point_, point_, linear_, point_};
            DUCT_TRY(BindImages(gpu, ctx, slot.ao, sizeof(AoUniforms), aoImages, samplers,
                                slot.aoTextures));
            auto& commands = ctx.commandList;
            DUCT_TRY(commands.SetComputePipeline(ao_.pipeline));
            DUCT_TRY(commands.SetComputeBindGroup(0, ao_.layout, slot.ao.group));
            return commands.Dispatch(Workgroups(width), Workgroups(height), 1);
        },
        {.displayName = "GTAO temporal"}));
    for (const auto read :
         {spatial.output, frame.motion, spatial.normal, spatial.depth, spatial.workingDepth})
        DUCT_TRY(graph.Read(read, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    if (frame.aoHistory)
        for (const auto read : frame.previous)
            DUCT_TRY(graph.Read(read, rhi::ResourceState::ShaderRead, kCompute, kQueue));
    DUCT_TRY(graph.Write(frame.ao, rhi::ResourceState::ShaderWrite, kCompute, kQueue,
                         /*fullOverwrite=*/true));
    for (const auto write : frame.next)
        DUCT_TRY(graph.Write(write, rhi::ResourceState::ShaderWrite, kCompute, kQueue));
    return Result<void>::Ok();
}

auto TemporalPass::Finish(gpu_runtime::Runtime& gpu, TemporalView& view,
                          render::FrameSerial submitted, rhi::GpuRetirementToken token)
    -> Result<void> {
    const auto frame = std::exchange(view.frame, {});
    if (!frame.prepared || submitted.value == 0)
        return Result<void>::Ok();
    if (frame.slot && !view.draws.empty())
        frame.slot->transformsRead = true;
    view.committed = view.pending;
    view.prevEntityTransforms.swap(view.currEntityTransforms);
    if (frame.ao != fg::kInvalidResourceHandle) {
        if (frame.replacement) {
            DUCT_TRY(RetireHistory(gpu, view.history, token));
            view.history = std::exchange(view.replacement, {});
        } else if (view.replacement.ao[0].IsValid()) {
            // An abandoned resize may have prepared a generation the view no longer needs.
            DUCT_TRY(RetireHistory(gpu, view.replacement, token));
        }
        view.history.read = frame.write;
        view.history.produced[frame.write] = submitted;
        view.committed.index = view.pending.index + 1u;
    } else if (!view.pending.valid) {
        return Retire(gpu, view, token);
    } else {
        DUCT_TRY(RetireHistory(gpu, view.history, token));
        DUCT_TRY(RetireHistory(gpu, view.replacement, token));
        for (auto& slot : view.slots) {
            DUCT_TRY(RetireBinding(gpu, slot.ao, token));
            slot.aoTextures = {};
        }
    }
    return Result<void>::Ok();
}

auto TemporalPass::Retire(gpu_runtime::Runtime& gpu, TemporalView& view,
                          rhi::GpuRetirementToken token) -> Result<void> {
    DUCT_TRY(RetireHistory(gpu, view.history, token));
    DUCT_TRY(RetireHistory(gpu, view.replacement, token));
    for (auto& slot : view.slots) {
        DUCT_TRY(RetireBinding(gpu, slot.ao, token));
        DUCT_TRY(RetireBinding(gpu, slot.camera, token));
        DUCT_TRY(RetireBinding(gpu, slot.dynamic, token));
        for (auto* buffer : {&slot.staging, &slot.transforms}) {
            if (buffer->IsValid()) {
                DUCT_TRY(gpu.RetireBuffer(*buffer, token));
                buffer->Reset();
            }
        }
    }
    view.slots.clear();
    return Result<void>::Ok();
}

auto TemporalPass::Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto& device = gpu.GetDevice();
    camera_.Destroy(device);
    ao_.Destroy(device);
    for (const auto pso : motionPsos_)
        if (pso.IsValid())
            device.DestroyGraphicsPipeline(pso);
    if (motionLayout_.IsValid())
        device.DestroyPipelineLayout(motionLayout_);
    if (motionBindings_.IsValid())
        device.DestroyBindGroupLayout(motionBindings_);
    for (const std::span<const rhi::ShaderHandle> shaders :
         {std::span<const rhi::ShaderHandle>{motionVs_},
          std::span<const rhi::ShaderHandle>{motionFs_}})
        for (const auto shader : shaders)
            if (shader.IsValid())
                device.DestroyShaderModule(shader);
    for (const auto sampler : {point_, linear_})
        if (sampler.IsValid())
            DUCT_TRY(gpu.ReleaseSampler(sampler, token));
    *this = {};
    return Result<void>::Ok();
}
} // namespace duct::render_pipeline_forward
