#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/d3d12_device_test_access.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <span>
#include <sstream>
#include <utility>

namespace {

using namespace duct;
using namespace duct::rhi;
using d3d12::DeviceTestAccess;
constexpr std::uint32_t kExtent = 8;
constexpr auto kFormat = Format::R8G8B8A8_UNorm;
constexpr std::array<float, 16> kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct LightmappedModelPush {
    std::array<float, 12> affine;
    std::array<std::uint32_t, 4> pageGrid;
};
static_assert(sizeof(LightmappedModelPush) == 64);
static_assert(offsetof(LightmappedModelPush, pageGrid) == 48);
constexpr LightmappedModelPush kModelPush{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}, {0, 1, 1, 0}};

struct QueueGate {
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;
    ~QueueGate() {
        if (fence) {
            EXPECT_TRUE(SUCCEEDED(fence->Signal(1)));
        }
    }
};

class D3D12FramePixelSrv : public tests::rendering::RhiResourceContract {
  protected:
    void SetUp() override {
        RequireIndexedTable();
        RhiResourceContract::SetUp();
        if (HasFatalFailure())
            return;
        auto gpu = gpu_runtime::Runtime::Create({.device = device_.get()});
        ASSERT_TRUE(gpu.IsOk()) << FormatError(gpu.GetError());
        gpu_ = std::make_unique<gpu_runtime::Runtime>(std::move(gpu).Unwrap());
    }

    struct Version {
        BindGroupHandle group;
        std::array<TextureHandle, 4> images;
        BufferHandle lights;
        std::array<std::uint32_t, 6> values;
    };

    [[nodiscard]] auto CreatePipeline() -> Result<void> {
        DUCT_TRY_ASSIGN(auto library,
                        shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
        const shader::Id forward{"scene_renderer.forward"};
        DUCT_TRY_ASSIGN(auto vertex,
                        library.FindVariantStage({forward, "shadowed_lightmapped", {"main"}},
                                                 shader::Stage::Vertex, Backend::D3D12));
        DUCT_TRY_ASSIGN(
            auto fragment,
            library.FindVariantStage({forward, "shadowed_local_reflections_lightmapped", {"main"}},
                                     shader::Stage::Fragment, Backend::D3D12));
        DUCT_TRY_ASSIGN(auto vertexShader,
                        device_->CreateShaderModule({.format = ShaderBytecodeFormat::Dxil,
                                                     .stage = ShaderStage::Vertex,
                                                     .bytecode = vertex.bytecode.bytes}));
        shaders_.push_back(vertexShader);
        std::ifstream file(std::filesystem::path(DUCT_SHADER_DIR) /
                               "compiled/tests/frame_pixel_srv.frag.dxil",
                           std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (size <= 0) {
            return Result<void>::Err(ErrorCode::FileNotFound, "Frame SRV fixture DXIL unavailable",
                                     ErrorSubsystem::Rendering);
        }
        std::vector<std::byte> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
            return Result<void>::Err(ErrorCode::InvalidData, "Frame SRV fixture DXIL truncated",
                                     ErrorSubsystem::Rendering);
        }
        DUCT_TRY_ASSIGN(auto pixelShader,
                        device_->CreateShaderModule({.format = ShaderBytecodeFormat::Dxil,
                                                     .stage = ShaderStage::Fragment,
                                                     .bytecode = bytes}));
        shaders_.push_back(pixelShader);

        auto reflection = fragment.reflection;
        reflection.pushConstants = vertex.reflection.pushConstants;
        const auto descriptor = shader::BuildPipelineLayoutDescriptor(reflection);
        constexpr std::array<std::string_view, 4> order{"Frame", "SceneResources", "Environment",
                                                        "Shadow"};
        for (std::size_t index = 0; index < order.size(); ++index) {
            const auto group = std::ranges::find_if(descriptor.groups, [&](const auto& candidate) {
                return candidate.group.value == order[index];
            });
            if (group == descriptor.groups.end()) {
                return Result<void>::Err(ErrorCode::InvalidData, "Fixture lacks a Forward group",
                                         ErrorSubsystem::Rendering);
            }
            for (const auto& resource : group->resources) {
                bindings_[index].push_back({.binding = resource.slot,
                                            .type = resource.type,
                                            .stages = resource.stages,
                                            .count = resource.count,
                                            .sampledView = resource.sampledView});
            }
            if (index == 1) {
                using gpu_runtime::MaterialRowHandle;
                DUCT_TRY_ASSIGN(groupLayouts_[index],
                                gpu_->EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                 MaterialRowHandle::kCapacity));
                continue;
            }
            DUCT_TRY_ASSIGN(groupLayouts_[index],
                            device_->CreateBindGroupLayout({.bindings = bindings_[index]}));
            bindGroupLayouts_.push_back(groupLayouts_[index]);
        }
        const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = sizeof(kModelPush)};
        DUCT_TRY_ASSIGN(layout_, device_->CreatePipelineLayout({.bindGroupLayouts = groupLayouts_,
                                                                .pushConstantRanges = {&push, 1}}));
        layouts_.push_back(layout_);

        const std::array attributes{
            VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x3, .offset = 0},
            VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x3, .offset = 12},
            VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x2, .offset = 24},
            VertexAttributeDesc{.location = 3, .format = VertexFormat::Float32x4, .offset = 32},
            VertexAttributeDesc{.location = 4, .format = VertexFormat::Float32x2, .offset = 48},
            VertexAttributeDesc{.location = 5, .format = VertexFormat::Float32x4, .offset = 56},
        };
        const auto& input = vertex.reflection.vertexInput.attributes;
        const auto rect = std::ranges::find_if(input, [](const shader::VertexAttribute& attr) {
            return attr.binding == 1 && attr.location == 6;
        });
        if (rect == input.end())
            return Result<void>::Err(ErrorCode::InvalidData, "Fixture needs the Lightmap IA stream",
                                     ErrorSubsystem::Rendering);
        const std::array rectAttributes{VertexAttributeDesc{
            .location = rect->location, .format = rect->format, .offset = rect->offset}};
        const std::array vertexLayouts{
            VertexBufferLayoutDesc{.stride = 72, .attributes = attributes},
            VertexBufferLayoutDesc{.binding = rect->binding,
                                   .stride = rect->stride,
                                   .attributes = rectAttributes,
                                   .stepMode = rect->stepMode}};
        const std::array selectorAttributes{VertexAttributeDesc{.location = 7,
                                                                .format = VertexFormat::UInt32,
                                                                .semanticName = "TEXCOORD",
                                                                .semanticIndex = 3}};
        const std::array indexedLayouts{
            vertexLayouts[0], vertexLayouts[1],
            VertexBufferLayoutDesc{.binding = 2,
                                   .stride = 4,
                                   .attributes = selectorAttributes,
                                   .stepMode = VertexStepMode::PerInstance}};
        DUCT_TRY_ASSIGN(pipeline_,
                        device_->CreateGraphicsPipeline({.vertexShader = vertexShader,
                                                         .fragmentShader = pixelShader,
                                                         .pipelineLayout = layout_,
                                                         .colorAttachmentFormat = kFormat,
                                                         .vertexBuffers = indexedLayouts,
                                                         .cullMode = CullMode::None}));
        pipelines_.push_back(pipeline_);

        const auto loadFragment = [&](const shader::Package& package) -> Result<ShaderHandle> {
            DUCT_TRY_ASSIGN(auto shader,
                            device_->CreateShaderModule({.format = ShaderBytecodeFormat::Dxil,
                                                         .stage = ShaderStage::Fragment,
                                                         .bytecode = package.bytecode.bytes}));
            shaders_.push_back(shader);
            return Result<ShaderHandle>::Ok(shader);
        };
        DUCT_TRY_ASSIGN(auto forwardPixel, loadFragment(fragment));
        GraphicsPipelineDesc geometry{
            .vertexShader = vertexShader,
            .fragmentShader = forwardPixel,
            .pipelineLayout = layout_,
            .colorAttachmentFormat = Format::R16G16B16A16_SFloat,
            .vertexBuffers = indexedLayouts,
            .depthStencil = {.depthTestEnable = true,
                             .depthCompareOp = CompareOp::Equal,
                             .depthAttachmentFormat = Format::D32_SFloat}};
        DUCT_TRY_ASSIGN(auto main, device_->CreateGraphicsPipeline(geometry));
        pipelines_.push_back(main);
        DUCT_TRY_ASSIGN(
            auto prepass,
            library.FindVariantStage(
                {{"scene_renderer.depth_normal"}, "shadowed_lightmapped_masked", {"main"}},
                shader::Stage::Fragment, Backend::D3D12));
        DUCT_TRY_ASSIGN(geometry.fragmentShader, loadFragment(prepass));
        const auto& frame = bindings_[0];
        const auto ubo = std::ranges::find(frame, 0U, &BindGroupLayoutEntry::binding);
        DUCT_TRY_ASSIGN(auto frameOnly,
                        device_->CreateBindGroupLayout({.bindings = std::span{&*ubo, 1}}));
        bindGroupLayouts_.push_back(frameOnly);
        auto depthLayouts = groupLayouts_;
        depthLayouts[0] = frameOnly;
        const auto range = prepass.reflection.pushConstants.front();
        const std::array depthPush{
            push,
            PushConstantRange{.stages = range.stages, .offset = range.offset, .size = range.size}};
        DUCT_TRY_ASSIGN(prepassLayout_,
                        device_->CreatePipelineLayout(
                            {.bindGroupLayouts = depthLayouts, .pushConstantRanges = depthPush}));
        layouts_.push_back(prepassLayout_);
        geometry.pipelineLayout = prepassLayout_;
        geometry.colorAttachmentFormat = kFormat;
        geometry.depthStencil.depthCompareOp = CompareOp::Less;
        geometry.depthStencil.depthWriteEnable = true;
        DUCT_TRY_ASSIGN(auto depthNormal, device_->CreateGraphicsPipeline(geometry));
        pipelines_.push_back(depthNormal);
        return Result<void>::Ok();
    }

    void TearDown() override {
        if (indexed_.Group().IsValid())
            gpu_->CancelIndexedVersion(std::move(indexed_));
        if (gpu_) {
            device_->WaitIdle();
            gpu_.reset();
        }
        RhiResourceContract::TearDown();
    }

    [[nodiscard]] auto Texture(const TextureDesc& desc) -> Result<TextureHandle> {
        DUCT_TRY_ASSIGN(auto texture, device_->CreateTexture(desc));
        textures_.push_back(texture);
        return Result<TextureHandle>::Ok(texture);
    }

    [[nodiscard]] auto Sampled(std::span<const std::uint32_t> reds) -> Result<TextureHandle> {
        DUCT_TRY_ASSIGN(auto texture,
                        Texture({.width = 1,
                                 .height = 1,
                                 .arrayLayers = static_cast<std::uint32_t>(reds.size()),
                                 .format = kFormat,
                                 .usage = TextureUsage::Sampled | TextureUsage::TransferDst}));
        for (std::size_t layer = 0; layer < reds.size(); ++layer) {
            const std::array bytes{std::byte(reds[layer]), std::byte{0}, std::byte{0},
                                   std::byte{255}};
            DUCT_TRY(device_->WriteBuffer(upload_, 0, bytes));
            DUCT_TRY(
                device_->CopyBufferToTexture(upload_, texture,
                                             {.bufferRowLength = pitch_ / 4,
                                              .subresource = {0, static_cast<std::uint32_t>(layer)},
                                              .width = 1,
                                              .height = 1}));
        }
        return Result<TextureHandle>::Ok(texture);
    }

    auto Group(std::size_t index) -> Result<BindGroupHandle> {
        DUCT_TRY_ASSIGN(auto group, device_->AllocateBindGroup(groupLayouts_[index]));
        bindGroups_.push_back(group);
        return Result<BindGroupHandle>::Ok(group);
    }

    [[nodiscard]] auto PrepareResources() -> Result<void> {
        pitch_ = static_cast<std::uint32_t>(
            device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        upload_ = Buffer({.size = pitch_,
                          .usage = BufferUsage::TransferSrc,
                          .memoryUsage = MemoryUsage::CpuToGpu});
        const std::array<float, 64> zero{};
        frameUniform_ = Buffer(
            {.size = 256, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
        auto frame = zero;
        std::ranges::copy(kIdentity, frame.begin());
        DUCT_TRY(device_->WriteBuffer(frameUniform_, 0, std::as_bytes(std::span{frame})));
        std::array<std::array<float, 18>, 3> vertices{};
        vertices[0][0] = vertices[0][1] = -1;
        vertices[1][0] = 3;
        vertices[1][1] = -1;
        vertices[2][0] = -1;
        vertices[2][1] = 3;
        for (auto& vertex : vertices) {
            vertex[5] = vertex[8] = vertex[11] = 1.0F;
        }
        mesh_ = Buffer({.size = sizeof(vertices),
                        .usage = BufferUsage::Vertex,
                        .memoryUsage = MemoryUsage::CpuToGpu});
        DUCT_TRY(device_->WriteBuffer(mesh_, 0, std::as_bytes(std::span{vertices})));
        const std::array<float, 4> rect{};
        rect_ = Buffer({.size = sizeof(rect),
                        .usage = BufferUsage::Vertex,
                        .memoryUsage = MemoryUsage::CpuToGpu});
        DUCT_TRY(device_->WriteBuffer(rect_, 0, std::as_bytes(std::span{rect})));
        DUCT_TRY_ASSIGN(sampler_, device_->CreateSampler({}));
        samplers_.push_back(sampler_);
        DUCT_TRY_ASSIGN(auto sampled, Sampled(std::array{0U}));
        using gpu_runtime::BindlessResourceKind;
        DUCT_TRY_ASSIGN(auto textureSlot,
                        gpu_->AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture}));
        DUCT_TRY_ASSIGN(auto samplerSlot,
                        gpu_->AllocateBindlessSlot({.kind = BindlessResourceKind::Sampler}));
        DUCT_TRY_ASSIGN(auto sampler, gpu_->AcquireSampler({}));
        DUCT_TRY(gpu_->UpdateBindlessSlot(textureSlot, {sampled}));
        DUCT_TRY(gpu_->UpdateSamplerPair(samplerSlot, sampler, sampler));
        std::array<std::uint32_t, gpu_runtime::MaterialRowHandle::kStride / sizeof(std::uint32_t)>
            row{};
        std::fill_n(row.begin() + 56, 5, textureSlot.index);
        std::fill_n(row.begin() + 61, 5, samplerSlot.index);
        const std::array dependencies{textureSlot, samplerSlot};
        DUCT_TRY_ASSIGN(material_, gpu_->AllocateIndexedRow());
        DUCT_TRY(gpu_->WriteIndexedRow(material_, std::as_bytes(std::span{row}), dependencies));
        DUCT_TRY_ASSIGN(auto cube, Texture({.width = 1,
                                            .height = 1,
                                            .arrayLayers = 6,
                                            .format = kFormat,
                                            .dimension = TextureDimension::TextureCube,
                                            .usage = TextureUsage::Sampled}));
        DUCT_TRY_ASSIGN(
            shadowDepth_,
            Texture({.format = Format::D32_SFloat,
                     .usage = TextureUsage::Sampled | TextureUsage::DepthStencilAttachment,
                     .optimizedClearValue = TextureOptimizedClearValue{.depth = 1.0F}}));
        const auto shadowUniform = Buffer(
            {.size = 512, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
        const std::array<std::uint32_t, 128> shadowZeros{};
        DUCT_TRY(device_->WriteBuffer(shadowUniform, 0, std::as_bytes(std::span{shadowZeros})));
        const auto emptyShadowMetadata =
            Buffer({.size = 16, .usage = BufferUsage::Storage | BufferUsage::TransferDst});
        DUCT_TRY(device_->WriteBuffer(upload_, 0, std::as_bytes(std::span{shadowZeros}).first(16)));
        DUCT_TRY(device_->CopyBuffer(upload_, emptyShadowMetadata, 0, 0, 16));
        for (std::size_t i = 2; i < groupLayouts_.size(); ++i) {
            DUCT_TRY_ASSIGN(fixedGroups_[i - 1], Group(i));
            std::vector<BindGroupWrite> writes;
            for (const auto& binding : bindings_[i]) {
                for (std::uint32_t n = 0; n < binding.count; ++n) {
                    auto& write = writes.emplace_back();
                    write.bindGroup = fixedGroups_[i - 1];
                    write.binding = binding.binding;
                    write.arrayElement = n;
                    write.type = binding.type;
                    if (binding.type == BindingType::UniformBuffer) {
                        write.buffer = {.buffer = shadowUniform, .range = 512U};
                    } else if (i == 3 && binding.type == BindingType::ReadOnlyStorageBuffer) {
                        write.buffer = {.buffer = emptyShadowMetadata, .range = 16, .stride = 4};
                    } else if (i == 3) {
                        write.image = {.texture = shadowDepth_, .sampler = sampler_};
                    } else {
                        const bool isCube = i == 2 && binding.binding != 4;
                        write.image = {.texture = isCube ? cube : sampled, .sampler = sampler_};
                    }
                }
            }
            DUCT_TRY(device_->UpdateBindGroup(writes));
        }
        DUCT_TRY_ASSIGN(targetImage_,
                        Texture({.width = kExtent,
                                 .height = kExtent,
                                 .format = kFormat,
                                 .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                                 .optimizedClearValue = TextureOptimizedClearValue{}}));
        return Result<void>::Ok();
    }

    [[nodiscard]] auto MakeVersion(std::array<std::uint32_t, 6> values) -> Result<Version> {
        Version v{.values = values};
        for (std::size_t i = 0; i < 3; ++i) {
            DUCT_TRY_ASSIGN(v.images[i], Sampled(std::span{values}.subspan(i, 1)));
        }
        DUCT_TRY_ASSIGN(v.images[3], Sampled(std::span{values}.last(2)));
        v.lights = Buffer({.size = 4, .usage = BufferUsage::Storage | BufferUsage::TransferDst});
        DUCT_TRY(device_->WriteBuffer(upload_, 0, std::as_bytes(std::span{values}.subspan(3, 1))));
        DUCT_TRY(device_->CopyBuffer(upload_, v.lights, 0, 0, 4));
        return Result<Version>::Ok(v);
    }

    [[nodiscard]] auto BindVersion(Version& v) -> Result<void> {
        DUCT_TRY_ASSIGN(v.group, Group(0));
        constexpr std::array slots{0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
        std::array<BindGroupWrite, slots.size()> writes;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto& write = writes[i];
            const auto binding = slots[i];
            write.bindGroup = v.group;
            write.binding = binding;
            if (binding < 2) {
                write.type = BindingType::UniformBuffer;
                write.buffer = {.buffer = frameUniform_, .range = 256};
            } else if (binding == 5) {
                write.type = BindingType::ReadOnlyStorageBuffer;
                write.buffer = {.buffer = v.lights, .range = 4, .stride = 4};
            } else {
                write.type = BindingType::CombinedImageSampler;
                write.image = {.texture =
                                   v.images[binding >= 7 ? 0U : (binding == 6 ? 3U : binding - 2)],
                               .sampler = sampler_};
            }
        }
        return device_->UpdateBindGroup(writes);
    }

    [[nodiscard]] auto Record(CommandList& cmd, const Version& left, const Version& right,
                              BufferHandle readback = {}) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto frame, device_->GetFrameResourceContext());
        DUCT_TRY_ASSIGN(const auto buffers, gpu_->GetIndexedVersionBuffers(frame));
        DUCT_TRY_ASSIGN(indexed_, gpu_->PrepareIndexedVersion(frame));
        ResourceBarrierDesc materialBarrier{.kind = ResourceBarrierKind::Buffer,
                                            .buffer = buffers.records,
                                            .before = writtenSlots_.contains(frame.frameSlot)
                                                          ? ResourceState::ShaderRead
                                                          : ResourceState::Common,
                                            .after = ResourceState::CopyDst};
        DUCT_TRY(cmd.TransitionResources({&materialBarrier, 1}));
        DUCT_TRY(gpu_->EncodeIndexedCopies(indexed_, cmd));
        materialBarrier.before = ResourceState::CopyDst;
        materialBarrier.after = ResourceState::ShaderRead;
        DUCT_TRY(cmd.TransitionResources({&materialBarrier, 1}));
        const RenderingInfo shadow{
            .hasColor = false,
            .hasDepth = true,
            .depthAttachment = {.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                           .texture = shadowDepth_},
                                .format = Format::D32_SFloat,
                                .storeOp = StoreOp::Store,
                                .finalState = ResourceState::DepthWrite},
            .renderWidth = 1,
            .renderHeight = 1,
        };
        DUCT_TRY(cmd.BeginRendering(shadow));
        DUCT_TRY(cmd.EndRendering());
        const ResourceBarrierDesc toSample{.texture = shadow.depthAttachment.target,
                                           .before = ResourceState::DepthWrite,
                                           .after = ResourceState::ShaderRead};
        DUCT_TRY(cmd.TransitionResources({&toSample, 1}));

        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                            .texture = targetImage_};
        rendering.colorAttachment.format = kFormat;
        rendering.colorAttachment.finalState = ResourceState::CopySrc;
        rendering.renderWidth = rendering.renderHeight = kExtent;
        DUCT_TRY(cmd.BeginRendering(rendering));
        DUCT_TRY(cmd.SetPipeline(pipeline_));
        DUCT_TRY(cmd.SetVertexBuffer(mesh_));
        DUCT_TRY(cmd.SetVertexBufferAt(1, rect_, 0));
        DUCT_TRY(cmd.SetVertexBufferAt(2, gpu_->IndexedSelectorBuffer(),
                                       std::uint64_t{material_.index} * sizeof(std::uint32_t)));
        DUCT_TRY(cmd.SetBindGroup(1, layout_, indexed_.Group()));
        for (std::uint32_t slot = 2; slot < groupLayouts_.size(); ++slot) {
            DUCT_TRY(cmd.SetBindGroup(slot, layout_, fixedGroups_[slot - 1]));
        }
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto x = i * (kExtent / 2);
            DUCT_TRY(cmd.SetViewport(
                {.x = static_cast<float>(x), .width = kExtent / 2, .height = kExtent}));
            DUCT_TRY(cmd.SetScissor(
                {.x = static_cast<std::int32_t>(x), .width = kExtent / 2, .height = kExtent}));
            DUCT_TRY(cmd.SetBindGroup(0, layout_, i == 0 ? left.group : right.group));
            DUCT_TRY(cmd.PushConstants(layout_, ShaderStageMask::Vertex, 0,
                                       std::as_bytes(std::span{&kModelPush, 1})));
            DUCT_TRY(cmd.Draw(3));
        }
        DUCT_TRY(cmd.EndRendering());
        if (!readback.IsValid()) {
            return Result<void>::Ok();
        }
        DUCT_TRY(cmd.CopyTextureToBuffer(targetImage_, readback, pitch_));
        DUCT_TRY_ASSIGN(auto info, device_->GetPresentationTargetInfo(target_));
        RenderingInfo present;
        present.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                          .presentationTarget = target_};
        present.colorAttachment.format = info.colorFormat;
        present.colorAttachment.finalState = ResourceState::Present;
        present.renderWidth = info.width;
        present.renderHeight = info.height;
        DUCT_TRY(cmd.BeginRendering(present));
        DUCT_TRY(cmd.EndRendering());
        return cmd.End();
    }

    void ReadPixels(BufferHandle readback, const Version& l, const Version& r,
                    const std::filesystem::path& evidencePath) {
        std::vector<std::byte> bytes(pitch_ * kExtent);
        const auto read = device_->ReadBuffer(readback, 0, bytes);
        ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
        std::ostringstream csv;
        csv << "x,y,r,g,b,a\n";
        for (std::size_t y = 0; y < kExtent; ++y) {
            for (std::size_t x = 0; x < kExtent; ++x) {
                const auto& v = x < kExtent / 2 ? l : r;
                const auto offset = y * pitch_ + x * 4;
                const std::array expected =
                    y < kExtent / 2 ? std::array{v.values[0], v.values[1], v.values[2], v.values[3]}
                                    : std::array{v.values[x < kExtent / 2 ? 4 : 5], 0U, 0U, 255U};
                csv << x << ',' << y;
                for (std::size_t c = 0; c < expected.size(); ++c) {
                    const auto actual = std::to_integer<unsigned>(bytes[offset + c]);
                    EXPECT_EQ(actual, expected[c]) << "pixel " << x << "," << y << " channel " << c;
                    csv << ',' << actual;
                }
                csv << '\n';
            }
        }
        const auto evidence =
            tests::rendering::WriteCurrentGpuGateEvidenceText(evidencePath, csv.str());
        EXPECT_TRUE(evidence.IsOk()) << evidence.GetError().Message();
        const auto rgba = [&](std::size_t x, std::size_t y) {
            const auto i = y * pitch_ + x * 4;
            return std::to_string(std::to_integer<unsigned>(bytes[i])) + "," +
                   std::to_string(std::to_integer<unsigned>(bytes[i + 1])) + "," +
                   std::to_string(std::to_integer<unsigned>(bytes[i + 2])) + "," +
                   std::to_string(std::to_integer<unsigned>(bytes[i + 3]));
        };
        std::cout << "GPU readback: left t2..t5=" << rgba(1, 1) << " left t6=" << rgba(1, 6)
                  << " right t2..t5=" << rgba(6, 1) << " right t6=" << rgba(6, 6) << "\n";
    }

    void Free(Version& version) {
        device_->FreeBindGroup(version.group);
        std::erase(bindGroups_, version.group);
        version.group.Reset();
    }

    [[nodiscard]] auto FreeViews() const -> std::uint32_t {
        return device_->CaptureDescriptorHeapDiagnostics().viewDescriptors.freeCount;
    }

    std::array<std::vector<BindGroupLayoutEntry>, 4> bindings_;
    std::array<BindGroupLayoutHandle, 4> groupLayouts_;
    std::array<BindGroupHandle, 3> fixedGroups_;
    PipelineHandle layout_, pipeline_;
    std::unique_ptr<gpu_runtime::Runtime> gpu_;
    gpu_runtime::IndexedVersionLease indexed_;
    gpu_runtime::MaterialRowHandle material_;
    std::set<std::uint32_t> writtenSlots_;
    PipelineHandle prepassLayout_{};
    BufferHandle frameUniform_, mesh_, rect_, upload_;
    SamplerHandle sampler_;
    TextureHandle shadowDepth_, targetImage_;
    std::uint32_t pitch_ = 0;
};

TEST_F(D3D12FramePixelSrv, MixedTablesValidateEachSlotAndTrackUsesOncePerRecording) {
    const std::array entries{
        BindGroupLayoutEntry{5, BindingType::CombinedImageSampler, ShaderStageMask::Fragment},
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Vertex},
        BindGroupLayoutEntry{2, BindingType::Sampler, ShaderStageMask::Fragment}};
    const auto layout = device_->CreateBindGroupLayout({.bindings = entries}).Unwrap();
    bindGroupLayouts_.push_back(layout);
    const auto pipeline =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&layout, 1}}).Unwrap();
    layouts_.push_back(pipeline);
    const auto group = device_->AllocateBindGroup(layout).Unwrap();
    bindGroups_.push_back(group);
    const auto uniform = Buffer({.size = 256, .usage = BufferUsage::Uniform});
    const auto image =
        Texture({.width = 1, .height = 1, .format = kFormat, .usage = TextureUsage::Sampled})
            .Unwrap();
    const auto sampler = device_->CreateSampler({}).Unwrap();
    samplers_.push_back(sampler);
    const std::array writes{
        BindGroupWrite{
            .bindGroup = group, .binding = 0, .buffer = {.buffer = uniform, .range = 256}},
        BindGroupWrite{.bindGroup = group,
                       .binding = 5,
                       .type = BindingType::CombinedImageSampler,
                       .image = {image, sampler}},
        BindGroupWrite{
            .bindGroup = group, .binding = 2, .type = BindingType::Sampler, .sampler = {sampler}}};
    // First leave the uniform unwritten, then leave just the separate sampler unwritten.
    for (std::size_t count : {0U, 2U, 3U, 3U}) {
        if (count != 0)
            ASSERT_TRUE(device_->UpdateBindGroup(std::span{writes}.first(count)).IsOk());
        auto* cmd = device_->AcquireQueueCommandList(GpuQueueClass::Graphics).Unwrap();
        ASSERT_TRUE(cmd->Begin().IsOk());
        const auto& recording = DeviceTestAccess::Recording(*cmd);
        EXPECT_TRUE(recording.UsedBuffers().empty());
        if (count != writes.size()) {
            const auto bound = cmd->SetBindGroup(0, pipeline, group);
            ASSERT_TRUE(bound.IsErr());
            EXPECT_EQ(bound.GetError().Message(),
                      count == 0 ? "SetBindGroup: descriptor element has not been written"
                                 : "SetBindGroup: sampler element has not been written");
        } else {
            // Exercise a missing logical slot, not just an unwritten but allocated descriptor.
            auto& slots =
                DeviceTestAccess::DescriptorSlots(static_cast<d3d12::Device&>(*device_), group);
            auto last = slots.back();
            slots.pop_back();
            const auto missing = cmd->SetBindGroup(0, pipeline, group);
            slots.push_back(last);
            ASSERT_TRUE(missing.IsErr());
            EXPECT_EQ(missing.GetError().Message(),
                      "SetBindGroup: root table descriptor is missing");
            for (int bind = 0; bind < 3; ++bind)
                ASSERT_TRUE(cmd->SetBindGroup(0, pipeline, group).IsOk());
            ASSERT_EQ(recording.UsedBindGroups().size(), 1U);
            EXPECT_EQ(recording.UsedBindGroups().front(), group);
            ASSERT_EQ(recording.UsedBuffers().size(), 1U);
            EXPECT_EQ(recording.UsedBuffers().front(), uniform);
            ASSERT_EQ(recording.UsedTextures().size(), 1U);
            EXPECT_EQ(recording.UsedTextures().front(), image);
            ASSERT_EQ(recording.UsedPipelineLayouts().size(), 1U);
            EXPECT_EQ(recording.UsedPipelineLayouts().front(), pipeline);
        }
        ASSERT_TRUE(cmd->End().IsOk());
        ASSERT_TRUE(device_->DiscardQueueCommandList(*cmd).IsOk());
    }
}

TEST_F(D3D12FramePixelSrv, FullForwardLayoutIsolatesInstancesAndRetiresTableVersions) {
    auto pipeline = CreatePipeline();
    ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
    auto& native = static_cast<d3d12::Device&>(*device_);
    const auto cost = DeviceTestAccess::RootDwordCost(native, layout_);
    ASSERT_TRUE(cost.IsOk()) << cost.GetError().Message();
    ASSERT_EQ(cost.Unwrap(), 25U);
    const auto depthNormalCost = DeviceTestAccess::RootDwordCost(native, prepassLayout_);
    ASSERT_TRUE(depthNormalCost.IsOk()) << depthNormalCost.GetError().Message();
    EXPECT_EQ(depthNormalCost.Unwrap(), 35U);
    std::cout << "Native depth-normal PSO accepted: " << depthNormalCost.Unwrap() << " DWORD\n";
    std::cout << "Native root signature / graphics PSO accepted: " << cost.Unwrap() << " DWORD\n";
    auto prepared = PrepareResources();
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto a = MakeVersion({11, 23, 35, 47, 59, 71});
    auto b = MakeVersion({19, 31, 43, 55, 67, 79});
    auto c = MakeVersion({83, 97, 109, 121, 133, 145});
    ASSERT_TRUE(a.IsOk()) << a.GetError().Message();
    ASSERT_TRUE(b.IsOk()) << b.GetError().Message();
    ASSERT_TRUE(c.IsOk()) << c.GetError().Message();
    for (auto* v : {&a.Unwrap(), &b.Unwrap(), &c.Unwrap()}) {
        const auto bound = BindVersion(*v);
        ASSERT_TRUE(bound.IsOk()) << bound.GetError().Message();
    }

    auto alternate = device_->CreateSampler({.addressU = AddressMode::ClampToEdge});
    ASSERT_TRUE(alternate.IsOk()) << alternate.GetError().Message();
    samplers_.push_back(alternate.Unwrap());
    const BindGroupWrite partial{
        .bindGroup = b.Unwrap().group,
        .binding = 2,
        .type = BindingType::CombinedImageSampler,
        .image = {.texture = b.Unwrap().images[0], .sampler = alternate.Unwrap()}};
    const auto rebound = device_->UpdateBindGroup(std::span{&partial, 1});
    ASSERT_TRUE(rebound.IsOk()) << rebound.GetError().Message();

    auto* cmd = BeginCommands();
    ASSERT_NE(cmd, nullptr);
    const auto recorded = Record(*cmd, c.Unwrap(), a.Unwrap());
    ASSERT_TRUE(recorded.IsOk()) << recorded.GetError().Message();
    const auto beforeCancel = FreeViews();
    auto aborted = device_->AbortPresentationBatch(std::move(*batch_));
    batch_.reset();
    ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    gpu_->CancelIndexedVersion(std::move(indexed_));
    Free(c.Unwrap());
    constexpr auto kFrameViewDescriptors = 9U;
    EXPECT_EQ(FreeViews(), beforeCancel + kFrameViewDescriptors);
    std::cout << "Cancel: free view descriptors " << beforeCancel << " -> " << FreeViews() << "\n";

    const auto readback = Buffer({.size = pitch_ * kExtent,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    cmd = BeginCommands();
    ASSERT_NE(cmd, nullptr);
    auto frame = device_->GetFrameResourceContext();
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    const auto rendered = Record(*cmd, a.Unwrap(), b.Unwrap(), readback);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();

    // Only the test holds the native queue: prove retirement before and after completion, not
    // merely that the GPU happened to complete quickly on this machine.
    QueueGate gate;
    ASSERT_TRUE(SUCCEEDED(DeviceTestAccess::NativeDevice(native).CreateFence(
        0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate.fence))));
    ASSERT_TRUE(SUCCEEDED(DeviceTestAccess::GraphicsQueue(native).Wait(gate.fence.Get(), 1)));
    auto result = device_->SubmitAndPresent(std::move(*batch_), *cmd);
    batch_.reset();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto* submission = std::get_if<SubmittedPresentationBatch>(&result.Unwrap());
    ASSERT_NE(submission, nullptr);
    ASSERT_TRUE(gpu_->SubmitIndexedVersion(std::move(indexed_),
                                           device_->GraphicsRetirementToken(
                                               submission->Progress(), frame.Unwrap().frameSerial))
                    .IsOk());
    writtenSlots_.insert(frame.Unwrap().frameSlot);
    EXPECT_FALSE(device_->IsGpuProgressRetired(submission->Progress()));
    const auto pending = FreeViews();
    Free(a.Unwrap());
    EXPECT_EQ(FreeViews(), pending);
    const auto replacement = BindVersion(c.Unwrap());
    ASSERT_TRUE(replacement.IsOk()) << replacement.GetError().Message();
    EXPECT_EQ(FreeViews(), pending - kFrameViewDescriptors);
    ASSERT_TRUE(SUCCEEDED(gate.fence->Signal(1)));
    gate.fence.Reset();
    const auto done = device_->WaitForFrameCompletion(frame.Unwrap());
    ASSERT_TRUE(done.IsOk()) << done.GetError().Message();
    EXPECT_EQ(FreeViews(), pending);
    std::cout << "Submit progress=" << submission->Progress().value << ": free views " << pending
              << " -> " << pending - kFrameViewDescriptors << " -> " << FreeViews() << "\n";
    ReadPixels(readback, a.Unwrap(), b.Unwrap(), "frame-ab.csv");

    cmd = BeginCommands();
    ASSERT_NE(cmd, nullptr);
    frame = device_->GetFrameResourceContext();
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    const auto switched = Record(*cmd, b.Unwrap(), c.Unwrap(), readback);
    ASSERT_TRUE(switched.IsOk()) << switched.GetError().Message();
    result = device_->SubmitAndPresent(std::move(*batch_), *cmd);
    batch_.reset();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    submission = std::get_if<SubmittedPresentationBatch>(&result.Unwrap());
    ASSERT_NE(submission, nullptr);
    ASSERT_TRUE(gpu_->SubmitIndexedVersion(std::move(indexed_),
                                           device_->GraphicsRetirementToken(
                                               submission->Progress(), frame.Unwrap().frameSerial))
                    .IsOk());
    const auto switchedDone = device_->WaitForFrameCompletion(frame.Unwrap());
    ASSERT_TRUE(switchedDone.IsOk()) << switchedDone.GetError().Message();
    ReadPixels(readback, b.Unwrap(), c.Unwrap(), "frame-bc.csv");
}

} // namespace
