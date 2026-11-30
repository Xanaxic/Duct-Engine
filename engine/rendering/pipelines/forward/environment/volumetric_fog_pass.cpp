#include "engine/rendering/pipelines/forward/volumetric_fog_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <cmath>

namespace duct::render_pipeline_forward {
namespace {
namespace fg = frame_graph;
using namespace rhi;

constexpr auto kFormat = Format::R16G16B16A16_SFloat;
constexpr auto kUsage = TextureUsage::Storage | TextureUsage::Sampled;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = fg::FrameQueueIntent::Graphics;
constexpr auto kReaders = ShaderStageMask::Fragment | ShaderStageMask::Compute;
constexpr std::array kNames{"volumetric_fog_inject", "volumetric_fog_temporal",
                            "volumetric_fog_integrate"};

auto Halton(std::uint32_t index, unsigned base) -> float {
    float result = 0.0F;
    float weight = 1.0F;
    while (index != 0) {
        weight /= static_cast<float>(base);
        result += weight * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

bool SameBinding(const BufferBinding& a, const BufferBinding& b) {
    return a.buffer == b.buffer && a.offset == b.offset && a.range == b.range &&
           a.stride == b.stride;
}

auto Sample(BindGroupHandle group, unsigned binding, TextureHandle image, SamplerHandle sampler,
            unsigned element = 0) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .arrayElement = element,
            .type = BindingType::CombinedImageSampler,
            .image = {image, sampler}};
}

auto Store(BindGroupHandle group, unsigned binding, TextureHandle texture) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = texture}};
}

auto Buffer(BindGroupHandle group, unsigned binding, BufferBinding buffer,
            BindingType type = BindingType::UniformBuffer) -> BindGroupWrite {
    return {.bindGroup = group, .binding = binding, .type = type, .buffer = buffer};
}

auto Read(fg::Builder& builder, fg::ResourceHandle resource) -> Result<void> {
    return builder.Read(resource, ResourceState::ShaderRead, kCompute, kGraphics);
}

} // namespace

auto BuildFroxelGrid(render::Extent2D extent, const math::float4x4& projection, float distance)
    -> std::optional<FroxelGrid> {
    if (extent.width == 0 || extent.height == 0 || projection.m[2][3] == 0.0F)
        return std::nullopt;
    const auto inverse = projection.TryInverse();
    if (inverse.IsErr())
        return std::nullopt;
    const auto p = inverse.Unwrap() * math::float4{0, 0, 0, 1};
    const float nearDistance = -p.z / p.w;
    if (!std::isfinite(nearDistance) || !std::isfinite(distance) ||
        !(distance > std::max(0.01F, nearDistance)))
        return std::nullopt;
    const auto w = static_cast<double>(extent.width), h = static_cast<double>(extent.height);
    const auto pitch = std::max({8.0, std::max(w, h) / 240.0, std::min(w, h) / 135.0});
    return FroxelGrid{extent, static_cast<std::uint32_t>(std::ceil(w / pitch)),
                      static_cast<std::uint32_t>(std::ceil(h / pitch)),
                      std::clamp(distance * 0.08F, 1.5F, 4.0F), distance};
}

auto FroxelBoundary(std::uint32_t boundary, const FroxelGrid& grid) noexcept -> float {
    if (boundary == kFroxelDepth)
        return grid.distance;
    return grid.depthScale * std::expm1(std::log1p(grid.distance / grid.depthScale) *
                                        (static_cast<float>(boundary) / kFroxelDepth));
}

auto FroxelCoordinate(float distance, const FroxelGrid& grid) noexcept -> float {
    return kFroxelDepth * (std::log1p(std::max(distance, 0.0F) / grid.depthScale) /
                           std::log1p(grid.distance / grid.depthScale));
}

void VolumetricFogView::EndFrame(bool submitted) noexcept {
    if (submitted && pending) {
        readIndex ^= 1U;
        populated[readIndex] = initialized = true;
        history = pending;
        phase = (phase + 1) % 1024U;
    } else {
        history.reset();
    }
    pending.reset();
}

auto VolumetricFogPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders)
    -> Result<void> {
    gpu_ = &gpu;
    auto& device = gpu.GetDevice();
    for (std::size_t i = 0; i < programs_.size(); ++i) {
        auto& program = programs_[i];
        if (program.pipeline.IsValid())
            continue;
        const auto* name = kNames[i];
        DUCT_TRY_ASSIGN(auto package,
                        shaders.FindVariantStage({.shader = {std::string("scene_renderer.") + name},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Compute, device.GetBackend()));
        if (!program.group.IsValid()) {
            auto layout = shader::BuildPipelineLayoutDescriptor(package.reflection);
            DUCT_TRY_ASSIGN(auto group, FindLayoutGroup(layout, "PostprocessInput"));
            DUCT_TRY_ASSIGN(program.group, CreateBindGroupLayout(device, *group, name));
        }
        if (!program.layout.IsValid()) {
            DUCT_TRY_ASSIGN(program.layout,
                            device.CreatePipelineLayout(
                                {.bindGroupLayouts = {&program.group, 1}, .debugName = name}));
        }
        if (!program.shader.IsValid()) {
            DUCT_TRY_ASSIGN(program.shader, LoadShaderModule(device, package, name));
        }
        DUCT_TRY_ASSIGN(program.pipeline,
                        device.CreateComputePipeline({.computeShader = program.shader,
                                                      .pipelineLayout = program.layout,
                                                      .debugName = name}));
    }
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

auto VolumetricFogPass::Append(fg::Builder& graph, VolumetricFogView& view, const FroxelGrid& grid,
                               const FroxelHistory& current, bool cut,
                               const render::OutputId& output, FrameResourceContext frame,
                               GpuRetirementToken lastUse) -> Result<fg::ResourceHandle> {
    const bool sameGrid = view.allocated && *view.allocated == grid;
    if (view.allocated &&
        (view.allocated->width != grid.width || view.allocated->height != grid.height)) {
        const auto inputs = view.inputs;
        const auto uniforms = view.uniforms;
        DUCT_TRY(RetireView(view, lastUse));
        view.inputs = inputs;
        view.uniforms = uniforms;
    }
    view.allocated = grid;
    for (auto* texture :
         {&view.source, &view.historyTextures[0], &view.historyTextures[1], &view.integrated}) {
        if (!texture->IsValid()) {
            DUCT_TRY_ASSIGN(*texture, gpu_->CreateTexture({.width = grid.width,
                                                           .height = grid.height,
                                                           .depth = kFroxelDepth,
                                                           .format = kFormat,
                                                           .dimension = TextureDimension::Texture3D,
                                                           .usage = kUsage,
                                                           .debugName = "froxel"}));
        }
    }
    if (view.slots.size() < frame.framesInFlight)
        view.slots.resize(frame.framesInFlight);

    view.activeSlot = frame.frameSlot;
    const auto& previous = view.history;
    const auto sameSun = [&] {
        const auto& a = previous->sunDirectionScattering;
        const auto& b = current.sunDirectionScattering;
        const auto relative = [](float x, float y) {
            return std::abs(x - y) <= 0.15F * std::max(std::abs(x), std::abs(y));
        };
        const auto& x = previous->sunIrradianceInscattering;
        const auto& y = current.sunIrradianceInscattering;
        return a.w == b.w && a.x * b.x + a.y * b.y + a.z * b.z >= 0.996194698F &&
               relative(x.x, y.x) && relative(x.y, y.y) && relative(x.z, y.z) && x.w == y.w;
    };
    view.historyValid = sameGrid && !cut && previous && previous->world == current.world &&
                        previous->projection == current.projection &&
                        previous->localLights == current.localLights &&
                        previous->medium == current.medium && previous->tint == current.tint &&
                        previous->directionalShadows == current.directionalShadows &&
                        previous->irradiance == current.irradiance &&
                        previous->anisotropy == current.anisotropy &&
                        previous->extinction == current.extinction && sameSun();
    auto& u = view.uniforms;
    const auto& last = view.historyValid ? *previous : current;
    u.previousViewProjection = last.viewProjection;
    u.previousEyeNear = last.eyeNear;
    u.ambientScale.z = std::log1p(grid.distance / grid.depthScale);
    u.ambientScale.w =
        view.historyValid && last.viewProjection == current.viewProjection ? 1.0F : 0.0F;
    u.gridHistory = {grid.width, grid.height, kFroxelDepth, view.historyValid ? 1U : 0U};
    const auto phase = view.phase + 1;
    u.jitterHistoryWeight = {Halton(phase, 2), Halton(phase, 3), Halton(phase, 5), 0.92F};

    const auto descriptor = [&](bool initialized) {
        return fg::TextureDesc{.width = grid.width,
                               .height = grid.height,
                               .depth = kFroxelDepth,
                               .dimension = TextureDimension::Texture3D,
                               .usage = kUsage,
                               .format = kFormat,
                               .initialState = initialized ? ResourceState::ShaderRead
                                               : gpu_->GetDevice().GetBackend() == Backend::D3D12
                                                   ? ResourceState::Common
                                                   : ResourceState::Undefined,
                               .discardContentsBeforeFirstWrite =
                                   !initialized && gpu_->GetDevice().GetBackend() != Backend::D3D12,
                               .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                               .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                               .outputKind = fg::FrameOutputKind::Offscreen,
                               .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                               .initialShaderReadStages = kReaders,
                               .finalShaderReadStages = kReaders};
    };
    const auto source =
        graph.ImportTexture("Froxel source", view.source, descriptor(view.initialized));
    const auto integrated =
        graph.ImportTexture("Integrated fog", view.integrated, descriptor(view.initialized));
    const auto writeIndex = 1U - view.readIndex;
    const auto next = graph.ImportTexture("Froxel history write", view.historyTextures[writeIndex],
                                          descriptor(view.populated[writeIndex]));
    const auto read =
        view.historyValid
            ? graph.ImportHistoryTexture("Froxel history read",
                                         view.historyTextures[view.readIndex], descriptor(true),
                                         {.initialized = true,
                                          .initialState = ResourceState::ShaderRead,
                                          .lastProducedFrameSerial = last.serial})
            : fg::kInvalidResourceHandle;
    const auto append = [&](std::size_t i) {
        return graph.BeginPass(
            std::string(kNames[i]) + "/" + output.value, fg::PassType::Compute,
            [this, &view, i](fg::ExecuteContext& ctx) -> Result<void> {
                const auto& p = programs_[i];
                const auto& slot = view.slots[view.activeSlot];
                const auto group =
                    i == 0 ? slot.injection : slot.parityGroups[view.HistoryMode()][i - 1];
                const auto n = i == 2 ? 8U : 4U;
                const auto& size = *view.allocated;
                DUCT_TRY(ctx.commandList.SetComputePipeline(p.pipeline));
                DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, p.layout, group));
                return ctx.commandList.Dispatch((size.width + n - 1) / n, (size.height + n - 1) / n,
                                                i == 2 ? 1U : kFroxelDepth / 4U);
            },
            {.displayName = kNames[i]});
    };
    DUCT_TRY(append(0));
    const std::array objects{view.inputs.cascades[0],
                             view.inputs.cascades[1],
                             view.inputs.cascades[2],
                             view.inputs.cascades[3],
                             view.inputs.atlas,
                             view.inputs.shadowMetadata,
                             view.inputs.lightTable,
                             view.inputs.irradiance,
                             view.inputs.irradianceAtlases[0],
                             view.inputs.irradianceAtlases[1],
                             view.inputs.irradianceAtlases[2]};
    for (std::size_t i = 0; i < view.inputs.importedTextures.size(); ++i)
        view.inputs.importedTextures[i] = graph.FindResourceDeclarationFor(objects[i])->texture;
    for (std::size_t i = 0; i < view.inputs.importedBuffers.size(); ++i)
        view.inputs.importedBuffers[i] = graph.FindResourceDeclarationFor(objects[5 + i])->buffer;
    for (auto it = objects.begin(); it != objects.end(); ++it)
        if (*it != fg::kInvalidResourceHandle && std::find(objects.begin(), it, *it) == it)
            DUCT_TRY(Read(graph, *it));
    DUCT_TRY(graph.Write(source, ResourceState::ShaderWrite, kCompute, kGraphics));
    DUCT_TRY(append(1));
    DUCT_TRY(Read(graph, source));
    if (view.historyValid)
        DUCT_TRY(Read(graph, read));
    DUCT_TRY(graph.Write(next, ResourceState::ShaderWrite, kCompute, kGraphics));
    DUCT_TRY(append(2));
    DUCT_TRY(Read(graph, next));
    DUCT_TRY(graph.Write(integrated, ResourceState::ShaderWrite, kCompute, kGraphics));
    view.pending = current;
    return Result<fg::ResourceHandle>::Ok(integrated);
}

auto VolumetricFogPass::Bind(const fg::Physicalization& graph, VolumetricFogView& view,
                             FrameResourceContext frame, BufferBinding uniforms,
                             BufferBinding irradianceUniforms, const ShadowUniforms& shadows)
    -> Result<void> {
    auto& device = gpu_->GetDevice();
    auto& slot = view.slots[frame.frameSlot];
    const auto fogBytes = AlignUniformBindingRange(device, sizeof(VolumetricFogUniforms));
    const auto shadowBytes = AlignUniformBindingRange(device, sizeof(shadows));
    if (!slot.constants.IsValid()) {
        DUCT_TRY_ASSIGN(slot.constants,
                        gpu_->CreateBuffer({.size = fogBytes + shadowBytes,
                                            .usage = BufferUsage::Uniform,
                                            .memoryUsage = MemoryUsage::CpuToGpu,
                                            .debugName = "volumetric_fog_constants"}));
    }
    const auto allocate = [&](BindGroupHandle& group, std::size_t i) -> Result<void> {
        if (!group.IsValid()) {
            DUCT_TRY_ASSIGN(
                group, gpu_->AllocateBindGroup({.layout = programs_[i].group,
                                                .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                                .debugName = kNames[i]}));
        }
        return Result<void>::Ok();
    };
    DUCT_TRY(allocate(slot.injection, 0));
    const BufferBinding fog{.buffer = slot.constants, .range = fogBytes};
    const BufferBinding shadow{.buffer = slot.constants, .offset = fogBytes, .range = shadowBytes};
    DUCT_TRY(device.WriteBuffer(slot.constants, 0, std::as_bytes(std::span{&view.uniforms, 1})));
    DUCT_TRY(device.WriteBuffer(slot.constants, fogBytes, std::as_bytes(std::span{&shadows, 1})));
    const auto& in = view.inputs;
    std::array<TextureHandle, 6> images{in.importedTextures[0], in.importedTextures[1],
                                        in.importedTextures[2], in.importedTextures[3],
                                        in.importedTextures[4], in.ambient.texture};
    auto buffers = in.importedBuffers;
    const std::array textureResources{in.cascades[0], in.cascades[1], in.cascades[2],
                                      in.cascades[3], in.atlas};
    for (std::size_t i = 0; i < textureResources.size(); ++i) {
        if (images[i].IsValid())
            continue;
        const auto handle = graph.textureHandles.find(textureResources[i]);
        if (handle == graph.textureHandles.end())
            return Result<void>::Err(ErrorCode::InvalidState, "Froxel shadow texture is missing",
                                     ErrorSubsystem::Rendering);
        images[i] = handle->second;
    }
    const std::array bufferResources{in.shadowMetadata, in.lightTable};
    for (std::size_t i = 0; i < bufferResources.size(); ++i) {
        if (buffers[i].IsValid())
            continue;
        const auto handle = graph.bufferHandles.find(bufferResources[i]);
        if (handle == graph.bufferHandles.end())
            return Result<void>::Err(ErrorCode::InvalidState, "Froxel lighting buffer is missing",
                                     ErrorSubsystem::Rendering);
        buffers[i] = handle->second;
    }
    const auto sameImage = [](const auto& a, const auto& b) {
        return a.texture == b.texture && a.sampler == b.sampler;
    };
    if (!SameBinding(slot.frameBinding, uniforms) ||
        !SameBinding(slot.irradianceBinding, irradianceUniforms) ||
        !std::ranges::equal(slot.probeAtlases, in.probeAtlases, sameImage) ||
        slot.inputTextures != images || slot.inputBuffers != buffers ||
        slot.ambientSampler != in.ambient.sampler) {
        const auto injection = slot.injection;
        const auto storage = [&](std::uint32_t binding,
                                 BufferHandle buffer) -> Result<BindGroupWrite> {
            DUCT_TRY_ASSIGN(auto info, device.GetBufferInfo(buffer));
            return Result<BindGroupWrite>::Ok(Buffer(injection, binding, {buffer, 0, info.size, 4},
                                                     BindingType::ReadOnlyStorageBuffer));
        };
        DUCT_TRY_ASSIGN(auto metadata, storage(8, buffers[0]));
        DUCT_TRY_ASSIGN(auto lights, storage(12, buffers[1]));
        const auto probeAtlas = [&](std::uint32_t index) {
            const auto& image = in.probeAtlases[index];
            return Sample(injection, 14U + index, image.texture,
                          image.sampler.IsValid() ? image.sampler : linear_);
        };
        DUCT_TRY(gpu_->UpdateBindGroup(std::array{
            Buffer(injection, 0, fog), Buffer(injection, 1, uniforms), Buffer(injection, 2, shadow),
            Sample(injection, 3, images[0], nearest_), Sample(injection, 4, images[1], nearest_),
            Sample(injection, 5, images[2], nearest_), Sample(injection, 6, images[3], nearest_),
            Sample(injection, 7, images[4], nearest_), metadata, lights,
            Sample(injection, 10, images[5], in.ambient.sampler), Store(injection, 11, view.source),
            Buffer(injection, 13, irradianceUniforms), probeAtlas(0), probeAtlas(1),
            probeAtlas(2)}));
        slot.frameBinding = uniforms;
        slot.irradianceBinding = irradianceUniforms;
        slot.probeAtlases = in.probeAtlases;
        slot.inputTextures = images;
        slot.inputBuffers = buffers;
        slot.ambientSampler = in.ambient.sampler;
    }
    // Each acquired slot binds both destinations up front. A reset also needs a cohort whose
    // previous input is the initialized current source, not an unproduced history image.
    for (std::uint32_t mode = 0; mode < slot.parityGroups.size(); ++mode) {
        if (slot.bound[mode])
            continue;
        auto& [temporal, integrate] = slot.parityGroups[mode];
        DUCT_TRY(allocate(temporal, 1));
        DUCT_TRY(allocate(integrate, 2));
        const auto readIndex = mode % 2U;
        const auto target = view.historyTextures[1U - readIndex];
        const auto previous = mode < 2 ? view.historyTextures[readIndex] : view.source;
        DUCT_TRY(gpu_->UpdateBindGroup(
            std::array{Buffer(temporal, 0, fog), Sample(temporal, 1, view.source, nearest_),
                       Sample(temporal, 2, previous, linear_), Store(temporal, 3, target),
                       Buffer(integrate, 0, fog), Sample(integrate, 1, target, nearest_),
                       Store(integrate, 2, view.integrated)}));
        slot.bound[mode] = true;
    }
    return Result<void>::Ok();
}

auto VolumetricFogPass::RetireView(VolumetricFogView& view, GpuRetirementToken lastUse)
    -> Result<void> {
    if (!view.allocated)
        return Result<void>::Ok();
    for (auto& slot : view.slots) {
        if (slot.injection.IsValid())
            DUCT_TRY(gpu_->RetireBindGroup(slot.injection, lastUse));
        for (const auto& groups : slot.parityGroups)
            for (auto group : groups)
                if (group.IsValid())
                    DUCT_TRY(gpu_->RetireBindGroup(group, lastUse));
        if (slot.constants.IsValid())
            DUCT_TRY(gpu_->RetireBuffer(slot.constants, lastUse));
    }
    for (auto texture :
         {view.source, view.historyTextures[0], view.historyTextures[1], view.integrated})
        if (texture.IsValid())
            DUCT_TRY(gpu_->RetireTexture(texture, lastUse));
    view = {};
    return Result<void>::Ok();
}

auto VolumetricFogPass::Destroy(GpuRetirementToken lastUse) -> Result<void> {
    auto& device = gpu_->GetDevice();
    for (auto& p : programs_) {
        if (p.pipeline.IsValid())
            device.DestroyComputePipeline(p.pipeline);
        if (p.layout.IsValid())
            device.DestroyPipelineLayout(p.layout);
        if (p.group.IsValid())
            device.DestroyBindGroupLayout(p.group);
        if (p.shader.IsValid())
            device.DestroyShaderModule(p.shader);
        p = {};
    }
    for (auto sampler : {nearest_, linear_})
        if (sampler.IsValid())
            DUCT_TRY(gpu_->ReleaseSampler(sampler, lastUse));
    gpu_ = nullptr;
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
