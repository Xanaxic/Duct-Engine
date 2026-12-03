#include "physical_sky_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/scene_renderer/physical_atmosphere_shared.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <string>

namespace duct::render_pipeline_forward {
namespace {

namespace fg = frame_graph;
using namespace rhi;
using namespace scene_renderer;
using namespace scene_renderer::atmosphere;

constexpr auto kHdr = Format::R16G16B16A16_SFloat;
constexpr auto kLutUse = TextureUsage::Sampled | TextureUsage::Storage;
constexpr auto kCubeUse = TextureUsage::Sampled | TextureUsage::TransferDst;
constexpr auto kScratchUse = BufferUsage::Storage | BufferUsage::TransferSrc;
constexpr auto kGraphics = fg::FrameQueueIntent::Graphics;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kTransfer = fg::FrameAccessStage::Transfer;
constexpr auto kFragment = fg::FrameAccessStage::FragmentShader;
constexpr auto kSampleStages = ShaderStageMask::Fragment | ShaderStageMask::Compute;
constexpr unsigned kCubeSide = 64, kDiffuseSide = 16, kSpecularMips = 7;
constexpr unsigned kSkyWidth = 192, kSkyHeight = 108;
constexpr unsigned kTauWidth = 256, kTauHeight = 64, kMultiSide = 32;
constexpr unsigned kTexelBytes = 8, kFaces = 6;

enum ProgramId { Tau, Multiple, ViewLut, Raw, Filter, Count };

struct Program {
    BindGroupLayoutHandle groupLayout{};
    PipelineHandle layout{};
    PipelineHandle pipeline{};
    ShaderHandle shader{};
};

struct AtmosConstants {
    math::float4 mediumHeight;
    math::float4 groundSun;
};

struct SkyConstants {
    math::float4 directionDiameter;
    math::float4 irradianceHeight;
    math::float4 transmission;
};

struct CubeConstants {
    std::array<unsigned, 4> copy;
    math::float4 sunRoughness;
    math::float4 irradiance;
};

using Medium = std::array<float, 5>;

struct SkyKey {
    Medium medium{};
    math::float3 direction{};
    math::float3 irradiance{};
    bool operator==(const SkyKey& b) const noexcept {
        return medium == b.medium && direction.x == b.direction.x && direction.y == b.direction.y &&
               direction.z == b.direction.z && irradiance.x == b.irradiance.x &&
               irradiance.y == b.irradiance.y && irradiance.z == b.irradiance.z;
    }
};

struct CubeCopy {
    unsigned side = 0;
    unsigned offset = 0;
    unsigned pitch = 0;
    unsigned faceBytes = 0;
};

struct WorldSky {
    TextureHandle tau{}, multiple{}, reference{};
    BindGroupHandle referenceDraw{};
    std::map<float, PhysicalSkyHeightLut> captureHeights;
    BufferHandle scratch{};
    std::array<BindGroupHandle, Count> groups{};
    render_residency::EnvironmentRecord environment{};
    SkyKey current{}, submitted{};
    PhysicalSun sun{};
    bool ready = false;
    bool initialized = false;
    std::array<fg::ResourceHandle, 3> cubes{};
    fg::ResourceHandle tauResource{}, multipleResource{}, referenceResource{};
    bool recorded = false;
};

auto RetireAfterGraphics(Device& device) -> Result<GpuRetirementToken> {
    if (const auto token = device.LastSubmittedRetirementToken(); token.IsValid())
        return Result<GpuRetirementToken>::Ok(token);
    return device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "physical_sky");
}

auto Sample(BindGroupHandle group, unsigned slot, TextureHandle texture, SamplerHandle sampler)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = slot,
            .type = BindingType::CombinedImageSampler,
            .image = {.texture = texture, .sampler = sampler}};
}

auto Storage(BindGroupHandle group, unsigned slot, TextureHandle texture) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = slot,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = texture}};
}

auto Import(Device& device, fg::Builder& graph, TextureHandle image, unsigned width,
            unsigned height, TextureUsage use, bool initialized, const char* name,
            unsigned mips = 1, unsigned layers = 1) -> fg::ResourceHandle {
    const auto newState =
        device.GetBackend() == Backend::D3D12 ? ResourceState::Common : ResourceState::Undefined;
    return graph.ImportTexture(
        name, image,
        {.width = width,
         .height = height,
         .mipLevels = mips,
         .arrayLayers = layers,
         .dimension = layers == 1 ? TextureDimension::Texture2D : TextureDimension::TextureCube,
         .usage = use,
         .format = kHdr,
         .initialState = initialized ? ResourceState::ShaderRead : newState,
         .discardContentsBeforeFirstWrite = !initialized && newState == ResourceState::Undefined,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .outputKind = fg::FrameOutputKind::Offscreen,
         .outputPolicy = fg::FrameOutputPolicy::SameFrame,
         .initialShaderReadStages = kSampleStages,
         .finalShaderReadStages = kSampleStages});
}

auto Read(fg::Builder& b, fg::ResourceHandle texture, fg::FrameAccessStage stage = kCompute)
    -> Result<void> {
    return b.Read(texture, ResourceState::ShaderRead, stage, kGraphics);
}

auto Dispatch(CommandList& cmd, Program program, BindGroupHandle group,
              std::span<const std::byte> bytes, unsigned x, unsigned y, unsigned z = 1)
    -> Result<void> {
    DUCT_TRY(cmd.SetComputePipeline(program.pipeline));
    DUCT_TRY(cmd.SetComputeBindGroup(0, program.layout, group));
    DUCT_TRY(cmd.PushConstants(program.layout, ShaderStageMask::Compute, 0, bytes));
    return cmd.Dispatch(x, y, z);
}

auto CopyCube(CommandList& cmd, BufferHandle source, CubeCopy copy, TextureHandle target,
              unsigned mip) -> Result<void> {
    for (unsigned face = 0; face < kFaces; ++face)
        DUCT_TRY(cmd.CopyBufferToTexture(
            source, copy.offset + face * copy.faceBytes, copy.pitch, target,
            {.destinationSubresource = {.mipLevel = mip, .arrayLayer = face},
             .width = copy.side,
             .height = copy.side}));
    return Result<void>::Ok();
}

} // namespace

struct PhysicalSkyPass::State {
    gpu_runtime::Runtime* gpu{};
    std::array<Program, Count> programs{};
    SamplerHandle sampler{};
    BindGroupLayoutHandle skyGroup{};
    PipelineHandle skyLayout{}, skyPipeline{};
    ShaderHandle skyVertex{}, skyFragment{};
    std::array<CubeCopy, kSpecularMips> specular{};
    CubeCopy diffuse{};
    unsigned scratchBytes = 0;
    std::map<render::WorldId, WorldSky> worlds;

    auto Texture(unsigned width, unsigned height, const char* name, unsigned mips = 1,
                 unsigned layers = 1) -> Result<TextureHandle> {
        return gpu->CreateTexture(
            {.width = width,
             .height = height,
             .mipLevels = mips,
             .arrayLayers = layers,
             .format = kHdr,
             .dimension = layers == 1 ? TextureDimension::Texture2D : TextureDimension::TextureCube,
             .usage = layers == 1 ? kLutUse : kCubeUse,
             .debugName = name});
    }

    auto Group(BindGroupLayoutHandle layout, gpu_runtime::DescriptorKind kind, const char* name)
        -> Result<BindGroupHandle> {
        return gpu->AllocateBindGroup({.layout = layout, .kind = kind, .debugName = name});
    }

    auto RetireHeight(PhysicalSkyHeightLut& entry, GpuRetirementToken token) -> Result<void> {
        if (!entry.lut.IsValid())
            return Result<void>::Ok();
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, RetireAfterGraphics(gpu->GetDevice()));
        }
        for (auto* group : {&entry.compute, &entry.draw}) {
            if (group->IsValid())
                DUCT_TRY(gpu->RetireBindGroup(*group, token));
            group->Reset();
        }
        DUCT_TRY(gpu->RetireTexture(entry.lut, token));
        entry = {};
        return Result<void>::Ok();
    }

    auto EnsureHeight(WorldSky& w, PhysicalSkyHeightLut& entry) -> Result<void> {
        using enum gpu_runtime::DescriptorKind;
        if (entry.draw.IsValid())
            return Result<void>::Ok();
        const auto create = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(entry.lut, Texture(kSkyWidth, kSkyHeight, "Viewport sky view"));
            DUCT_TRY_ASSIGN(entry.compute, Group(programs[ViewLut].groupLayout, StorageTexture,
                                                 "physical_sky_view_compute"));
            DUCT_TRY_ASSIGN(entry.draw, Group(skyGroup, SampledTexture, "physical_sky_view_draw"));
            const std::array writes{Sample(entry.compute, 0, w.tau, sampler),
                                    Sample(entry.compute, 1, w.multiple, sampler),
                                    Storage(entry.compute, 2, entry.lut),
                                    Sample(entry.draw, 0, entry.lut, sampler)};
            return gpu->UpdateBindGroup(writes);
        };
        auto result = create();
        if (result.IsOk() || gpu->GetDevice().IsDeviceLost())
            return result;
        auto error = std::move(result).TakeError();
        auto cleanup = RetireHeight(entry, {});
        if (cleanup.IsErr())
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        return Result<void>::Err(std::move(error));
    }

    static void EndHeight(const WorldSky& world, PhysicalSkyHeightLut& entry, float height,
                          bool submitted) noexcept {
        if (entry.recorded && submitted) {
            entry.submittedHeight = height;
            entry.submittedSunElevation = world.current.direction.y;
            entry.submittedMedium = world.current.medium;
            entry.initialized = true;
        }
        entry.recorded = false;
    }

    auto RetireWorld(WorldSky& world, GpuRetirementToken token) -> Result<void> {
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, RetireAfterGraphics(gpu->GetDevice()));
        }
        for (auto& group : world.groups) {
            if (group.IsValid())
                DUCT_TRY(gpu->RetireBindGroup(group, token));
            group.Reset();
        }
        for (auto& [height, entry] : world.captureHeights)
            DUCT_TRY(RetireHeight(entry, token));
        world.captureHeights.clear();
        if (world.referenceDraw.IsValid()) {
            DUCT_TRY(gpu->RetireBindGroup(world.referenceDraw, token));
            world.referenceDraw.Reset();
        }
        auto& env = world.environment;
        if (env.bindGroup.IsValid()) {
            DUCT_TRY(gpu->RetireBindGroup(env.bindGroup, token));
            env.bindGroup.Reset();
        }
        for (auto* tex : {&world.tau, &world.multiple, &world.reference, &env.envCubemap.texture,
                          &env.irradianceCubemap.texture, &env.prefilterCubemap.texture}) {
            if (tex->IsValid())
                DUCT_TRY(gpu->RetireTexture(*tex, token));
            tex->Reset();
        }
        for (auto* buffer : {&world.scratch, &env.paramsUBO}) {
            if (buffer->IsValid())
                DUCT_TRY(gpu->RetireBuffer(*buffer, token));
            buffer->Reset();
        }
        return Result<void>::Ok();
    }

    auto MakeWorld(WorldSky& w) -> Result<void> {
        using enum gpu_runtime::DescriptorKind;
        if (w.ready)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(w.tau, Texture(kTauWidth, kTauHeight, "Atmosphere optical depth"));
        DUCT_TRY_ASSIGN(w.multiple,
                        Texture(kMultiSide, kMultiSide, "Atmosphere multiple scattering"));
        DUCT_TRY_ASSIGN(w.reference, Texture(kSkyWidth, kSkyHeight, "Sky view at 2 m"));
        auto& env = w.environment;
        DUCT_TRY_ASSIGN(env.envCubemap.texture,
                        Texture(kCubeSide, kCubeSide, "Sky radiance", 1, kFaces));
        DUCT_TRY_ASSIGN(env.irradianceCubemap.texture,
                        Texture(kDiffuseSide, kDiffuseSide, "Sky irradiance", 1, kFaces));
        DUCT_TRY_ASSIGN(env.prefilterCubemap.texture,
                        Texture(kCubeSide, kCubeSide, "Sky specular", kSpecularMips, kFaces));
        env.envCubemap.sampler = env.irradianceCubemap.sampler = env.prefilterCubemap.sampler =
            sampler;
        env.maxPrefilterLod = kSpecularMips - 1;
        DUCT_TRY_ASSIGN(w.scratch,
                        gpu->CreateBuffer({.size = scratchBytes,
                                           .usage = kScratchUse,
                                           .debugName = "Packed atmosphere cube pixels"}));
        for (unsigned i = 0; i < Count; ++i) {
            DUCT_TRY_ASSIGN(w.groups[i],
                            Group(programs[i].groupLayout, i < Raw ? StorageTexture : StorageBuffer,
                                  "physical_sky_compute"));
        }
        DUCT_TRY_ASSIGN(w.referenceDraw,
                        Group(skyGroup, SampledTexture, "physical_sky_reference_draw"));
        auto storage = [&](ProgramId program) {
            return BindGroupWrite{
                .bindGroup = w.groups[program],
                .binding = 1,
                .type = BindingType::StorageBuffer,
                .buffer = {.buffer = w.scratch, .range = scratchBytes, .stride = kTexelBytes}};
        };
        const std::array writes{
            Storage(w.groups[Tau], 0, w.tau),
            Sample(w.groups[Multiple], 0, w.tau, sampler),
            Storage(w.groups[Multiple], 1, w.multiple),
            Sample(w.groups[ViewLut], 0, w.tau, sampler),
            Sample(w.groups[ViewLut], 1, w.multiple, sampler),
            Storage(w.groups[ViewLut], 2, w.reference),
            Sample(w.referenceDraw, 0, w.reference, sampler),
            Sample(w.groups[Raw], 0, w.reference, sampler),
            storage(Raw),
            Sample(w.groups[Filter], 0, env.envCubemap.texture, sampler),
            storage(Filter),
        };
        DUCT_TRY(gpu->UpdateBindGroup(writes));
        w.ready = true;
        return Result<void>::Ok();
    }

    auto AppendLut(fg::Builder& graph, WorldSky& w, ProgramId id, BindGroupHandle group,
                   fg::ResourceHandle dst, float h, const std::string& name, const char* label)
        -> Result<void> {
        const auto& m = w.current.medium;
        const AtmosConstants constants{.mediumHeight = {m[0], m[1], h, 0.0F},
                                       .groundSun = {m[2], m[3], m[4], w.sun.direction.y}};
        const unsigned x = id == Multiple ? kMultiSide : (id == Tau ? kTauWidth : kSkyWidth) / 8;
        const unsigned y = id == Multiple ? kMultiSide
                           : id == Tau    ? kTauHeight / 8
                                          : (kSkyHeight + 7) / 8;
        DUCT_TRY(graph.BeginPass(
            name, fg::PassType::Compute,
            [program = programs[id], group, constants, x, y](fg::ExecuteContext& c) {
                return Dispatch(c.commandList, program, group,
                                std::as_bytes(std::span{&constants, 1}), x, y);
            },
            {.hasSideEffects = true, .displayName = label}));
        if (id != Tau)
            DUCT_TRY(Read(graph, w.tauResource));
        if (id == ViewLut)
            DUCT_TRY(Read(graph, w.multipleResource));
        return graph.Write(dst, ResourceState::ShaderWrite, kCompute, kGraphics);
    }

    auto AppendWorld(fg::Builder& graph, WorldSky& w, render::WorldId world) -> Result<void>;
};

auto PhysicalSkyPass::State::AppendWorld(fg::Builder& graph, WorldSky& w, render::WorldId world)
    -> Result<void> {
    const auto prefix = "physical_sky/" + std::to_string(world.value);
    const auto& env = w.environment;
    w.tauResource = Import(gpu->GetDevice(), graph, w.tau, kTauWidth, kTauHeight, kLutUse,
                           w.initialized, "AtmosphereTau");
    w.multipleResource = Import(gpu->GetDevice(), graph, w.multiple, kMultiSide, kMultiSide,
                                kLutUse, w.initialized, "AtmosphereMultiple");
    w.cubes = {
        Import(gpu->GetDevice(), graph, env.envCubemap.texture, kCubeSide, kCubeSide, kCubeUse,
               w.initialized, "SkyRadiance", 1, kFaces),
        Import(gpu->GetDevice(), graph, env.irradianceCubemap.texture, kDiffuseSide, kDiffuseSide,
               kCubeUse, w.initialized, "SkyIrradiance", 1, kFaces),
        Import(gpu->GetDevice(), graph, env.prefilterCubemap.texture, kCubeSide, kCubeSide,
               kCubeUse, w.initialized, "SkySpecular", kSpecularMips, kFaces),
    };
    const bool optics = !w.initialized || w.current.medium[0] != w.submitted.medium[0] ||
                        w.current.medium[1] != w.submitted.medium[1];
    const bool multiple = optics || w.current.medium != w.submitted.medium;
    const bool referenceDirty = multiple || w.current.direction.y != w.submitted.direction.y;
    const bool cubeDirty = !w.initialized || !(w.current == w.submitted);
    w.recorded = true;
    if (optics)
        DUCT_TRY(AppendLut(graph, w, Tau, w.groups[Tau], w.tauResource, 0.0F, prefix + "/tau",
                           "Atmosphere optical depth"));
    if (multiple)
        DUCT_TRY(AppendLut(graph, w, Multiple, w.groups[Multiple], w.multipleResource, 0.0F,
                           prefix + "/multiple", "Atmosphere multiple scattering"));
    w.referenceResource = Import(gpu->GetDevice(), graph, w.reference, kSkyWidth, kSkyHeight,
                                 kLutUse, w.initialized, "ReferenceSkyView");
    if (referenceDirty)
        DUCT_TRY(AppendLut(graph, w, ViewLut, w.groups[ViewLut], w.referenceResource,
                           kReferenceHeightKm, prefix + "/reference", "Reference sky view"));
    if (!cubeDirty)
        return Result<void>::Ok();

    const auto scratch = graph.ImportBuffer(
        "AtmosphereCubePixels", w.scratch,
        {.sizeBytes = scratchBytes,
         .usage = kScratchUse,
         .initialState = w.initialized ? ResourceState::CopySrc : ResourceState::Common,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .finalState = ResourceState::CopySrc});
    const auto& d = w.current.direction;
    const auto& e = w.current.irradiance;
    DUCT_TRY(graph.BeginPass(
        prefix + "/pack", fg::PassType::Compute,
        [program = programs[Raw], group = w.groups[Raw], copy = specular[0], d,
         e](fg::ExecuteContext& c) {
            const CubeConstants p{{copy.side, copy.offset, copy.pitch, copy.faceBytes},
                                  {d.x, d.y, d.z, 0.0F},
                                  {e.x, e.y, e.z, 0.0F}};
            return Dispatch(c.commandList, program, group, std::as_bytes(std::span{&p, 1}),
                            kCubeSide / 8, kCubeSide / 8, kFaces);
        },
        {.displayName = "Pack sky radiance cube"}));
    DUCT_TRY(Read(graph, w.referenceResource));
    DUCT_TRY(graph.Write(scratch, ResourceState::ShaderWrite, kCompute, kGraphics));
    DUCT_TRY(graph.BeginPass(prefix + "/copy_raw", fg::PassType::Copy,
                             [buffer = w.scratch, copy = specular[0],
                              cube = env.envCubemap.texture](fg::ExecuteContext& c) {
                                 return CopyCube(c.commandList, buffer, copy, cube, 0);
                             },
                             {.displayName = "Copy sky radiance cube"}));
    DUCT_TRY(graph.Read(scratch, ResourceState::CopySrc, kTransfer, kGraphics));
    DUCT_TRY(graph.Write(w.cubes[0], ResourceState::CopyDst, kTransfer, kGraphics));
    DUCT_TRY(graph.BeginPass(
        prefix + "/filter", fg::PassType::Compute,
        [this, group = w.groups[Filter]](fg::ExecuteContext& c) -> Result<void> {
            const auto filter = [&](CubeCopy copy, float roughness) {
                const CubeConstants p{{copy.side, copy.offset, copy.pitch, copy.faceBytes},
                                      {0.0F, 0.0F, 0.0F, roughness},
                                      {}};
                const unsigned groups = (copy.side + 7) / 8;
                return Dispatch(c.commandList, programs[Filter], group,
                                std::as_bytes(std::span{&p, 1}), groups, groups, kFaces);
            };
            DUCT_TRY(filter(diffuse, -1.0F));
            for (unsigned i = 1; i < kSpecularMips; ++i)
                DUCT_TRY(filter(specular[i], static_cast<float>(i) / (kSpecularMips - 1)));
            return Result<void>::Ok();
        },
        {.displayName = "Filter diffuse and GGX sky IBL"}));
    DUCT_TRY(Read(graph, w.cubes[0]));
    DUCT_TRY(graph.Write(scratch, ResourceState::ShaderWrite, kCompute, kGraphics));
    DUCT_TRY(graph.BeginPass(
        prefix + "/copy_ibl", fg::PassType::Copy,
        [this, buffer = w.scratch, irradiance = env.irradianceCubemap.texture,
         prefilter = env.prefilterCubemap.texture](fg::ExecuteContext& c) -> Result<void> {
            DUCT_TRY(CopyCube(c.commandList, buffer, diffuse, irradiance, 0));
            // Mip zero consumes the original packed pixels, so it is bit-exact with raw.
            for (unsigned i = 0; i < kSpecularMips; ++i)
                DUCT_TRY(CopyCube(c.commandList, buffer, specular[i], prefilter, i));
            return Result<void>::Ok();
        },
        {.hasSideEffects = true, .displayName = "Copy sky IBL"}));
    DUCT_TRY(graph.Read(scratch, ResourceState::CopySrc, kTransfer, kGraphics));
    DUCT_TRY(graph.Write(w.cubes[1], ResourceState::CopyDst, kTransfer, kGraphics));
    return graph.Write(w.cubes[2], ResourceState::CopyDst, kTransfer, kGraphics);
}

PhysicalSkyPass::PhysicalSkyPass() : state_(std::make_unique<State>()) {}
PhysicalSkyPass::~PhysicalSkyPass() = default;

bool PhysicalSkyPass::IsPrepared() const noexcept {
    return state_->gpu != nullptr;
}

auto PhysicalSkyPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                             BindGroupLayoutHandle frameLayout, Format color, Format depth)
    -> Result<void> {
    auto& s = *state_;
    if (s.skyPipeline.IsValid())
        return Result<void>::Ok();
    s.gpu = &gpu;
    auto& device = gpu.GetDevice();
    const auto create = [&]() -> Result<void> {
        constexpr std::array names{
            "scene_renderer.physical_sky_transmittance", "scene_renderer.physical_sky_multiple",
            "scene_renderer.physical_sky_view", "scene_renderer.physical_sky_cube",
            "scene_renderer.physical_sky_filter"};
        const auto package = [&](const char* name, shader::Stage stage) {
            return shaders.FindVariantStage(
                {.shader = {name}, .variant = "default", .entryPoint = {"main"}}, stage,
                device.GetBackend());
        };
        const auto group = [&](const shader::Package& p, const char* name) {
            const auto layout = shader::BuildPipelineLayoutDescriptor(p.reflection);
            return FindLayoutGroup(layout, "PostprocessInput").AndThen([&](const auto* g) {
                return CreateBindGroupLayout(device, *g, name);
            });
        };
        for (unsigned i = 0; i < Count; ++i) {
            DUCT_TRY_ASSIGN(auto compute, package(names[i], shader::Stage::Compute));
            auto& p = s.programs[i];
            DUCT_TRY_ASSIGN(p.groupLayout, group(compute, names[i]));
            const PushConstantRange push{.stages = ShaderStageMask::Compute,
                                         .size = i < Raw ? sizeof(AtmosConstants)
                                                         : sizeof(CubeConstants)};
            DUCT_TRY_ASSIGN(p.layout,
                            device.CreatePipelineLayout({.bindGroupLayouts = {&p.groupLayout, 1},
                                                         .pushConstantRanges = {&push, 1},
                                                         .debugName = names[i]}));
            DUCT_TRY_ASSIGN(p.shader, LoadShaderModule(device, compute, names[i]));
            DUCT_TRY_ASSIGN(p.pipeline, device.CreateComputePipeline({.computeShader = p.shader,
                                                                      .pipelineLayout = p.layout,
                                                                      .debugName = names[i]}));
        }
        DUCT_TRY_ASSIGN(auto vertex, package("scene_renderer.physical_sky", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(auto fragment,
                        package("scene_renderer.physical_sky", shader::Stage::Fragment));
        DUCT_TRY_ASSIGN(s.skyVertex, LoadShaderModule(device, vertex, "physical_sky_vertex"));
        DUCT_TRY_ASSIGN(s.skyFragment, LoadShaderModule(device, fragment, "physical_sky_fragment"));
        DUCT_TRY_ASSIGN(s.skyGroup, group(fragment, "physical_sky_view_layout"));
        const std::array layouts{frameLayout, s.skyGroup};
        const PushConstantRange push{.stages = ShaderStageMask::Fragment,
                                     .size = sizeof(SkyConstants)};
        DUCT_TRY_ASSIGN(s.skyLayout,
                        device.CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                     .pushConstantRanges = {&push, 1},
                                                     .debugName = "physical_sky_draw_layout"}));
        DUCT_TRY_ASSIGN(s.sampler, gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                                       .magFilter = FilterMode::Linear,
                                                       .mipFilter = FilterMode::Linear,
                                                       .addressU = AddressMode::ClampToEdge,
                                                       .addressV = AddressMode::ClampToEdge,
                                                       .addressW = AddressMode::ClampToEdge,
                                                       .maxLod = kSpecularMips - 1.0F,
                                                       .debugName = "physical_sky_linear_clamp"}));
        const auto& limits = device.GetFeatureProfile().limits;
        const auto row = std::lcm<std::uint64_t>(kTexelBytes, limits.bufferCopyRowPitchAlignment);
        const auto offset = std::lcm<std::uint64_t>(kTexelBytes, limits.bufferCopyOffsetAlignment);
        const auto align = [](std::uint64_t n, std::uint64_t a) { return (n + a - 1) / a * a; };
        const auto copy = [&](unsigned side) {
            const auto pitch = static_cast<unsigned>(align(side * kTexelBytes, row));
            const auto base = static_cast<unsigned>(align(s.scratchBytes, offset));
            const auto face = static_cast<unsigned>(align(pitch * side, offset));
            s.scratchBytes = base + kFaces * face;
            return CubeCopy{side, base, pitch, face};
        };
        for (unsigned i = 0; i < kSpecularMips; ++i)
            s.specular[i] = copy(kCubeSide >> i);
        s.diffuse = copy(kDiffuseSide);

        GraphicsPipelineDesc desc;
        desc.vertexShader = s.skyVertex;
        desc.fragmentShader = s.skyFragment;
        desc.pipelineLayout = s.skyLayout;
        desc.colorAttachmentFormat = color;
        desc.depthStencil.depthAttachmentFormat = depth;
        desc.debugName = "physical_sky_draw";
        DUCT_TRY_ASSIGN(s.skyPipeline, device.CreateGraphicsPipeline(desc));
        return Result<void>::Ok();
    };
    auto created = create();
    if (created.IsOk() || device.IsDeviceLost())
        return created;
    auto error = std::move(created).TakeError();
    auto cleanup = Destroy({});
    if (cleanup.IsErr())
        error = std::move(error).WithRelated(std::move(cleanup).TakeError());
    return Result<void>::Err(std::move(error));
}

auto PhysicalSkyPass::Prepare(render::WorldId id, PhysicalSkyView& view, float cameraY,
                              const scene::PhysicalSkySettings& sky, const PhysicalSun& sun,
                              bool capture, bool drawDisk)
    -> Result<render_residency::EnvironmentRecord*> {
    auto& s = *state_;
    auto& w = s.worlds[id];
    auto make = s.MakeWorld(w);
    if (make.IsErr()) {
        auto error = std::move(make).TakeError();
        if (!s.gpu->GetDevice().IsDeviceLost()) {
            auto cleanup = s.RetireWorld(w, {});
            if (cleanup.IsErr())
                error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        }
        return Result<render_residency::EnvironmentRecord*>::Err(std::move(error));
    }
    const auto& a = sky.skyGroundAlbedo;
    w.current = {{sky.skyHaze, sky.skyOzone, a.x, a.y, a.z},
                 sun.direction,
                 sun.irradiance * sky.skyIntensity};
    w.sun = sun;
    if (view.owned.lut.IsValid() && view.world != id)
        DUCT_TRY(RetireView(view, s.gpu->GetDevice().LastSubmittedRetirementToken()));
    view.world = id;
    view.height = std::max(cameraY * 0.001F, kReferenceHeightKm);
    view.disk = drawDisk && sky.skyShowSunDisk;
    constexpr float kCaptureReferenceToleranceKm = 0.05F;
    if (view.height == kReferenceHeightKm ||
        (capture && view.height <= kReferenceHeightKm + kCaptureReferenceToleranceKm)) {
        view.source = PhysicalSkyView::Source::Reference;
        view.height = kReferenceHeightKm;
    } else if (capture) {
        // Capture orientation does not affect the LUT. Above the reference band,
        // neighboring probes use 1 m altitude buckets within their frozen world.
        view.source = PhysicalSkyView::Source::CaptureHeight;
        view.height = std::round(view.height * 1000.0F) * 0.001F;
        DUCT_TRY(s.EnsureHeight(w, w.captureHeights[view.height]));
    } else {
        view.source = PhysicalSkyView::Source::ViewHeight;
        DUCT_TRY(s.EnsureHeight(w, view.owned));
    }
    return Result<render_residency::EnvironmentRecord*>::Ok(&w.environment);
}

auto PhysicalSkyPass::Append(fg::Builder& graph, PhysicalSkyView& view, std::string_view output)
    -> Result<PhysicalSkyReads> {
    auto& s = *state_;
    auto& w = s.worlds.at(view.world);
    if (!w.recorded)
        DUCT_TRY(s.AppendWorld(graph, w, view.world));
    auto resource = w.referenceResource;
    auto texture = w.reference;
    if (view.source != PhysicalSkyView::Source::Reference) {
        const bool capture = view.source == PhysicalSkyView::Source::CaptureHeight;
        auto& entry = capture ? w.captureHeights.at(view.height) : view.owned;
        if (!entry.recorded) {
            entry.resource = Import(s.gpu->GetDevice(), graph, entry.lut, kSkyWidth, kSkyHeight,
                                    kLutUse, entry.initialized, "ViewportSkyView");
            if (!entry.initialized || view.height != entry.submittedHeight ||
                w.current.direction.y != entry.submittedSunElevation ||
                w.current.medium != entry.submittedMedium) {
                const auto suffix =
                    capture ? std::to_string(view.world.value) + "/" + std::to_string(view.height)
                            : std::string(output);
                DUCT_TRY(s.AppendLut(
                    graph, w, ViewLut, entry.compute, entry.resource, view.height,
                    (capture ? "physical_sky/capture_height/" : "physical_sky/viewport/") + suffix,
                    "Observer sky view"));
            }
            entry.recorded = true;
        }
        resource = entry.resource;
        texture = entry.lut;
    }
    const auto& e = w.current.irradiance;
    return Result<PhysicalSkyReads>::Ok({.cubes = w.cubes,
                                         .view = resource,
                                         .opticsResources = {w.tauResource, w.multipleResource},
                                         .opticsTextures = {w.tau, w.multiple},
                                         .viewTexture = texture,
                                         .viewSampler = s.sampler,
                                         .viewIrradiance = e,
                                         .viewHeightKm = view.height,
                                         .sunDirection = w.sun.direction});
}

auto PhysicalSkyReads::Declare(fg::Builder& graph, bool readView) const -> Result<void> {
    if (view == fg::kInvalidResourceHandle)
        return Result<void>::Ok();
    for (auto cube : cubes)
        DUCT_TRY(Read(graph, cube, kFragment));
    if (readView)
        DUCT_TRY(Read(graph, view, kFragment));
    return Result<void>::Ok();
}

auto PhysicalSkyPass::Record(CommandList& cmd, PhysicalSkyView& view, BindGroupHandle frame)
    -> Result<void> {
    auto& s = *state_;
    const auto& w = s.worlds.at(view.world);
    const auto& d = w.sun.direction;
    const auto& e = w.current.irradiance;
    const auto& t = w.sun.transmission;
    const SkyConstants p{{d.x, d.y, d.z, view.disk ? w.sun.diameter : 0.0F},
                         {e.x, e.y, e.z, view.height},
                         {t.x, t.y, t.z, 0.0F}};
    DUCT_TRY(cmd.SetPipeline(s.skyPipeline));
    DUCT_TRY(cmd.SetBindGroup(0, s.skyLayout, frame));
    const auto draw = view.source == PhysicalSkyView::Source::Reference ? w.referenceDraw
                      : view.source == PhysicalSkyView::Source::CaptureHeight
                          ? w.captureHeights.at(view.height).draw
                          : view.owned.draw;
    DUCT_TRY(cmd.SetBindGroup(1, s.skyLayout, draw));
    DUCT_TRY(cmd.PushConstants(s.skyLayout, ShaderStageMask::Fragment, 0,
                               std::as_bytes(std::span{&p, 1})));
    return cmd.Draw(3);
}

void PhysicalSkyPass::EndFrame(bool submitted) noexcept {
    for (auto& [id, w] : state_->worlds) {
        if (w.recorded && submitted) {
            w.submitted = w.current;
            w.initialized = true;
        }
        w.recorded = false;
        for (auto& [height, entry] : w.captureHeights)
            State::EndHeight(w, entry, height, submitted);
    }
}

void PhysicalSkyPass::EndView(PhysicalSkyView& view, bool submitted) noexcept {
    if (view.owned.recorded)
        State::EndHeight(state_->worlds.at(view.world), view.owned, view.height, submitted);
}

auto PhysicalSkyPass::RetireView(PhysicalSkyView& view, GpuRetirementToken token) -> Result<void> {
    DUCT_TRY(state_->RetireHeight(view.owned, token));
    view = {};
    return Result<void>::Ok();
}

auto PhysicalSkyPass::RetireWorlds(const RenderSceneSource& source) -> Result<void> {
    auto& s = *state_;
    for (auto it = s.worlds.begin(); it != s.worlds.end();) {
        if (source.HasWorld(it->first)) {
            ++it;
            continue;
        }
        DUCT_TRY(s.RetireWorld(it->second, s.gpu->GetDevice().LastSubmittedRetirementToken()));
        it = s.worlds.erase(it);
    }
    return Result<void>::Ok();
}

auto PhysicalSkyPass::Destroy(GpuRetirementToken token) -> Result<void> {
    auto& s = *state_;
    if (!s.gpu)
        return Result<void>::Ok();
    auto& device = s.gpu->GetDevice();
    for (auto& [id, w] : s.worlds)
        DUCT_TRY(s.RetireWorld(w, token));
    if (s.sampler.IsValid()) {
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, RetireAfterGraphics(device));
        }
        DUCT_TRY(s.gpu->ReleaseSampler(s.sampler, token));
    }
    if (s.skyPipeline.IsValid())
        device.DestroyGraphicsPipeline(s.skyPipeline);
    if (s.skyLayout.IsValid())
        device.DestroyPipelineLayout(s.skyLayout);
    if (s.skyGroup.IsValid())
        device.DestroyBindGroupLayout(s.skyGroup);
    if (s.skyFragment.IsValid())
        device.DestroyShaderModule(s.skyFragment);
    if (s.skyVertex.IsValid())
        device.DestroyShaderModule(s.skyVertex);
    for (const auto& p : s.programs) {
        if (p.pipeline.IsValid())
            device.DestroyComputePipeline(p.pipeline);
        if (p.layout.IsValid())
            device.DestroyPipelineLayout(p.layout);
        if (p.groupLayout.IsValid())
            device.DestroyBindGroupLayout(p.groupLayout);
        if (p.shader.IsValid())
            device.DestroyShaderModule(p.shader);
    }
    s = {};
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
