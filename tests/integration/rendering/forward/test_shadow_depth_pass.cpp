#include "engine/core/error/result_macros.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
using namespace duct::rhi;
using duct::tests::rendering::RhiResourceContract;

TEST_F(RhiResourceContract, DescriptorRegisterRangesUseSharedAdmissionAndNativeLayouts) {
    for (const auto type : {BindingType::UniformBuffer, BindingType::CombinedImageSampler}) {
        std::array entries{BindGroupLayoutEntry{1, type, ShaderStageMask::Fragment, 4},
                           BindGroupLayoutEntry{2, type, ShaderStageMask::Fragment, 1}};
        EXPECT_TRUE(device_->CreateBindGroupLayout({entries}).IsErr());
        entries[1].count = 4;
        EXPECT_TRUE(device_->CreateBindGroupLayout({entries}).IsErr());
        for (const bool reverse : {false, true}) {
            for (int scenario = 0; scenario < 3; ++scenario) {
                entries = {BindGroupLayoutEntry{1, type, ShaderStageMask::Fragment, 4},
                           BindGroupLayoutEntry{scenario == 0 ? 5U : 8U, type,
                                                ShaderStageMask::Fragment, 3}};
                if (scenario == 2) {
                    entries[0].stages = ShaderStageMask::Vertex;
                    entries[1].binding = 2;
                }
                if (reverse) {
                    std::reverse(entries.begin(), entries.end());
                }
                auto group = device_->CreateBindGroupLayout({entries});
                ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
                bindGroupLayouts_.push_back(group.Unwrap());
                const auto handle = group.Unwrap();
                auto pipeline =
                    device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&handle, 1}});
                ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
                layouts_.push_back(pipeline.Unwrap());
            }
        }
        entries = {
            BindGroupLayoutEntry{1, type, ShaderStageMask::Vertex | ShaderStageMask::Fragment, 4},
            BindGroupLayoutEntry{2, type, ShaderStageMask::Compute, 1}};
        EXPECT_TRUE(device_->CreateBindGroupLayout({entries}).IsErr());
    }
}

class IndexedShadowDepth : public RhiResourceContract {
  protected:
    void SetUp() override {
        RequireIndexedTable();
        RhiResourceContract::SetUp();
    }
};

TEST_F(IndexedShadowDepth, ClearsAndDrawsOpaqueAndMaskedGeometryWithoutColor) {
    constexpr std::uint32_t size = 16;
    const auto pitch = std::max<std::uint64_t>(
        size * sizeof(float), device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    auto depth = device_->CreateTexture(
        {.width = size,
         .height = size,
         .format = Format::D32_SFloat,
         .usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled,
         .optimizedClearValue = TextureOptimizedClearValue{.depth = 1.0F}});
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    textures_.push_back(depth.Unwrap());
    auto albedo =
        device_->CreateTexture({.width = 2,
                                .height = 1,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(albedo.IsOk());
    textures_.push_back(albedo.Unwrap());
    const auto upload = Buffer(
        {.size = pitch, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    std::vector<std::byte> white(pitch, std::byte{255});
    white[3] = std::byte{0}; // A real texture cutout, independent of factor alpha.
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, white).IsOk());
    ASSERT_TRUE(
        device_
            ->CopyBufferToTexture(
                upload, albedo.Unwrap(),
                {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4), .width = 2, .height = 1})
            .IsOk());
    auto sampler = device_->CreateSampler({});
    ASSERT_TRUE(sampler.IsOk());
    samplers_.push_back(sampler.Unwrap());

    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    duct::shader::VariantKey key{
        .shader = {"scene_renderer.shadow_depth"}, .variant = "default", .entryPoint = {"main"}};
    for (const auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Vertex,
                             duct::shader::Stage::Fragment}) {
        auto package = library.Unwrap().FindVariantStage(key, stage, device_->GetBackend());
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        const auto& data = package.Unwrap();
        auto module = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = "main"});
        ASSERT_TRUE(module.IsOk()) << module.GetError().Message();
        shaders_.push_back(module.Unwrap());
        key.variant = "masked";
    }
    const BindGroupLayoutEntry frameEntry{
        .binding = 0, .type = BindingType::UniformBuffer, .stages = ShaderStageMask::Vertex};
    constexpr IndexedTableReservation abi{};
    constexpr auto fragment = ShaderStageMask::Fragment;
    const std::array materialEntries{
        BindGroupLayoutEntry{0, BindingType::ReadOnlyStorageBuffer, fragment, 1},
        BindGroupLayoutEntry{1, BindingType::SampledTexture, fragment, abi.sampledTextures,
                             SampledViewClass::Float2D},
        BindGroupLayoutEntry{2, BindingType::Sampler, fragment, abi.samplers}};
    auto frame = device_->CreateBindGroupLayout({.bindings = std::span{&frameEntry, 1}});
    ASSERT_TRUE(frame.IsOk());
    bindGroupLayouts_.push_back(frame.Unwrap());
    auto indexed = device_->CreateBindGroupLayout(
        {.bindings = materialEntries, .mode = DescriptorLayoutMode::Indexed});
    ASSERT_TRUE(indexed.IsOk()) << indexed.GetError().Message();
    bindGroupLayouts_.push_back(indexed.Unwrap());
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 128};
    auto layout = device_->CreatePipelineLayout(
        {.bindGroupLayouts = bindGroupLayouts_, .pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    auto group = device_->AllocateIndexedBindGroup(indexed.Unwrap(), 0);
    ASSERT_TRUE(group.IsOk());
    bindGroups_.push_back(group.Unwrap());
    const auto records = Buffer(
        {.size = abi.storageBufferBytes, .usage = BufferUsage::Storage | BufferUsage::TransferDst});
    constexpr auto rowFloats = IndexedTableReservation::kRecordStride / sizeof(float);
    std::array<std::array<float, rowFloats>, 2> materials{};
    for (std::size_t i = 0; i < materials.size(); ++i) {
        auto& material = materials[i];
        material[3] = i == 0 ? 0.25F : 0.75F;
        material[12] = 0.5F;
        material[13] = 1.0F; // Both rows are selected by the MASK pipeline.
        material[16] = material[21] = 1.0F;
    }
    const auto rowStaging = Buffer({.size = sizeof(materials),
                                    .usage = BufferUsage::TransferSrc,
                                    .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(rowStaging, 0, std::as_bytes(std::span{materials})).IsOk());
    const std::array writes{
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 0,
                       .type = BindingType::ReadOnlyStorageBuffer,
                       .buffer = {.buffer = records,
                                  .range = abi.storageBufferBytes,
                                  .stride = IndexedTableReservation::kRecordStride}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 1,
                       .type = BindingType::SampledTexture,
                       .sampledTexture = {.texture = albedo.Unwrap()}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 2,
                       .type = BindingType::Sampler,
                       .sampler = {.sampler = sampler.Unwrap()}}};
    ASSERT_TRUE(device_->UpdateBindGroup(writes).IsOk());
    ASSERT_TRUE(device_->SetIndexedBindGroupPublished(group.Unwrap(), true).IsOk());
    EXPECT_TRUE(device_->UpdateBindGroup(std::span{&writes[1], 1}).IsErr());
    std::array<std::array<float, 18>, 3> vertices{};
    vertices[0][0] = -0.8F;
    vertices[0][1] = -0.8F;
    vertices[1][0] = 0.8F;
    vertices[1][1] = -0.8F;
    vertices[2][0] = 0;
    vertices[2][1] = 0.8F;
    for (auto& vertex : vertices) {
        vertex[2] = 0.25F;
        vertex[6] = (vertex[0] + 0.8F) / 1.6F;
        vertex[7] = (vertex[1] + 0.8F) / 1.6F;
        vertex[17] = 1;
    }
    const auto vertexBuffer = Buffer({.size = sizeof(vertices),
                                      .usage = BufferUsage::Vertex,
                                      .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(vertexBuffer, 0, std::as_bytes(std::span{vertices})).IsOk());
    const std::array attributes{
        VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x3, .offset = 0},
        VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x2, .offset = 24},
        VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x2, .offset = 48},
        VertexAttributeDesc{.location = 3, .format = VertexFormat::Float32x4, .offset = 56}};
    const VertexBufferLayoutDesc vertexLayout{.stride = 72, .attributes = attributes};
    const VertexAttributeDesc selectorAttribute{.location = 4,
                                                .format = VertexFormat::UInt32,
                                                .semanticName = "TEXCOORD",
                                                .semanticIndex = 3};
    const std::array vertexLayouts{
        vertexLayout, VertexBufferLayoutDesc{.binding = 2,
                                             .stride = sizeof(std::uint32_t),
                                             .attributes = std::span{&selectorAttribute, 1},
                                             .stepMode = VertexStepMode::PerInstance}};
    constexpr std::array selectors{0u, 1u};
    const auto selector = Buffer({.size = sizeof(selectors),
                                  .usage = BufferUsage::Vertex,
                                  .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(selector, 0, std::as_bytes(std::span{selectors})).IsOk());
    const auto readback = Buffer({.size = pitch * size,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});

    auto output = device_->CreateTexture(
        {.width = size,
         .height = size,
         .format = Format::R8G8B8A8_UNorm,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled,
         .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(output.IsOk());
    textures_.push_back(output.Unwrap());
    const duct::shader::VariantKey sampleKey{
        .shader = {"ui.imgui"}, .variant = "default", .entryPoint = {"main"}};
    ShaderHandle sampleVertexShader, sampleFragmentShader;
    for (auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
        auto package = library.Unwrap().FindVariantStage(sampleKey, stage, device_->GetBackend());
        ASSERT_TRUE(package.IsOk());
        const auto& data = package.Unwrap();
        auto module = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = "main"});
        ASSERT_TRUE(module.IsOk());
        shaders_.push_back(module.Unwrap());
        (stage == duct::shader::Stage::Vertex ? sampleVertexShader : sampleFragmentShader) =
            module.Unwrap();
    }
    const BindGroupLayoutEntry sampleEntry{.binding = 0,
                                           .type = BindingType::CombinedImageSampler,
                                           .stages = ShaderStageMask::Fragment};
    auto sampleGroupLayout =
        device_->CreateBindGroupLayout({.bindings = std::span{&sampleEntry, 1}});
    ASSERT_TRUE(sampleGroupLayout.IsOk());
    bindGroupLayouts_.push_back(sampleGroupLayout.Unwrap());
    const PushConstantRange samplePush{.stages = ShaderStageMask::Vertex, .size = 16};
    auto sampleLayout =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
                                       .pushConstantRanges = std::span{&samplePush, 1}});
    ASSERT_TRUE(sampleLayout.IsOk());
    layouts_.push_back(sampleLayout.Unwrap());
    auto sampleGroup = device_->AllocateBindGroup(sampleGroupLayout.Unwrap());
    ASSERT_TRUE(sampleGroup.IsOk());
    bindGroups_.push_back(sampleGroup.Unwrap());
    const BindGroupWrite sampleWrite{
        .bindGroup = sampleGroup.Unwrap(),
        .binding = 0,
        .type = BindingType::CombinedImageSampler,
        .image = {.texture = depth.Unwrap(), .sampler = sampler.Unwrap()}};
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{&sampleWrite, 1}).IsOk());
    struct SampleVertex {
        float x, y, u, v;
        std::array<float, 4> color;
    };
    const std::array sampleVertices{SampleVertex{-1, -1, 0, 0, {1, 1, 1, 1}},
                                    SampleVertex{3, -1, 2, 0, {1, 1, 1, 1}},
                                    SampleVertex{-1, 3, 0, 2, {1, 1, 1, 1}}};
    const auto sampleBuffer = Buffer({.size = sizeof(sampleVertices),
                                      .usage = BufferUsage::Vertex,
                                      .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(
        device_->WriteBuffer(sampleBuffer, 0, std::as_bytes(std::span{sampleVertices})).IsOk());
    const std::array sampleAttributes{
        VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x2, .offset = 0},
        VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x2, .offset = 8},
        VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x4, .offset = 16}};
    const VertexBufferLayoutDesc sampleVertexLayout{.stride = sizeof(SampleVertex),
                                                    .attributes = sampleAttributes};
    auto samplePipeline =
        device_->CreateGraphicsPipeline({.vertexShader = sampleVertexShader,
                                         .fragmentShader = sampleFragmentShader,
                                         .pipelineLayout = sampleLayout.Unwrap(),
                                         .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                         .vertexBuffers = std::span{&sampleVertexLayout, 1}});
    ASSERT_TRUE(samplePipeline.IsOk()) << samplePipeline.GetError().Message();
    pipelines_.push_back(samplePipeline.Unwrap());

    for (int mode = 0; mode < 3; ++mode) {
        SCOPED_TRACE(mode); // Opaque, discarded MASK, covered MASK.
        GraphicsPipelineDesc desc;
        desc.vertexShader = shaders_[mode == 0 ? 0 : 1];
        if (mode != 0)
            desc.fragmentShader = shaders_[2];
        desc.pipelineLayout = layout.Unwrap();
        desc.vertexBuffers = std::span{vertexLayouts}.first(mode == 0 ? 1 : 2);
        desc.depthStencil = {.depthTestEnable = true,
                             .depthWriteEnable = true,
                             .depthCompareOp = CompareOp::Less,
                             .depthAttachmentFormat = Format::D32_SFloat};
        auto pipeline = device_->CreateGraphicsPipeline(desc);
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        pipelines_.push_back(pipeline.Unwrap());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        if (mode == 0) {
            ResourceBarrierDesc transition{.kind = ResourceBarrierKind::Buffer,
                                           .buffer = records,
                                           .before = ResourceState::Common,
                                           .after = ResourceState::CopyDst};
            ASSERT_TRUE(commands->TransitionResources({&transition, 1}).IsOk());
            ASSERT_TRUE(
                commands->CopyBufferRegion(rowStaging, 0, records, 0, sizeof(materials)).IsOk());
            transition.before = ResourceState::CopyDst;
            transition.after = ResourceState::ShaderRead;
            ASSERT_TRUE(commands->TransitionResources({&transition, 1}).IsOk());
        }
        RenderingInfo info;
        info.hasColor = false;
        info.hasDepth = true;
        info.renderWidth = info.renderHeight = size;
        info.depthAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                       .texture = depth.Unwrap()};
        info.depthAttachment.format = Format::D32_SFloat;
        info.depthAttachment.clearDepth = 1;
        info.depthAttachment.finalState = ResourceState::DepthWrite;
        ASSERT_TRUE(commands->BeginRendering(info).IsOk());
        ASSERT_TRUE(commands->SetViewport({.width = size, .height = size}).IsOk());
        ASSERT_TRUE(commands->SetScissor({.width = size, .height = size}).IsOk());
        ASSERT_TRUE(commands->SetPipeline(pipeline.Unwrap()).IsOk());
        if (mode != 0) {
            ASSERT_TRUE(commands->SetBindGroup(1, layout.Unwrap(), group.Unwrap()).IsOk());
            ASSERT_TRUE(commands
                            ->SetVertexBufferAt(2, selector,
                                                static_cast<std::uint64_t>(mode - 1) *
                                                    sizeof(std::uint32_t))
                            .IsOk());
        }
        ASSERT_TRUE(commands->SetVertexBuffer(vertexBuffer).IsOk());
        const std::array matrices{duct::math::float4x4::Identity(),
                                  duct::math::float4x4::Identity()};
        ASSERT_TRUE(commands
                        ->PushConstants(layout.Unwrap(), ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{matrices}))
                        .IsOk());
        ASSERT_TRUE(commands->Draw(3).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        RenderingInfo initialize;
        initialize.renderWidth = initialize.renderHeight = size;
        initialize.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                             .texture = output.Unwrap()};
        initialize.colorAttachment.format = Format::R8G8B8A8_UNorm;
        initialize.colorAttachment.finalState = ResourceState::ColorAttachment;
        ASSERT_TRUE(commands->BeginRendering(initialize).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        namespace fg = duct::frame_graph;
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        const auto sampled = builder.ImportTexture(
            "shadow_depth", depth.Unwrap(),
            {.width = size,
             .height = size,
             .usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled,
             .format = Format::D32_SFloat,
             .initialState = ResourceState::DepthWrite,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame});
        const auto color = builder.ImportTexture(
            "sampled_depth", output.Unwrap(),
            {.width = size,
             .height = size,
             .usage =
                 TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled,
             .format = Format::R8G8B8A8_UNorm,
             .initialState = ResourceState::ColorAttachment,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame});
        ASSERT_TRUE(
            builder
                .BeginPass(
                    "sample_shadow_depth", fg::PassType::Graphics,
                    [&](fg::ExecuteContext& ctx) -> duct::Result<void> {
                        RenderingInfo draw;
                        draw.renderWidth = draw.renderHeight = size;
                        draw.transitionPolicy = RenderingTransitionPolicy::External;
                        draw.colorAttachment.target = {.kind =
                                                           RenderingAttachmentTargetKind::Texture,
                                                       .texture = output.Unwrap()};
                        draw.colorAttachment.format = Format::R8G8B8A8_UNorm;
                        draw.colorAttachment.finalState = ResourceState::CopySrc;
                        DUCT_TRY(ctx.commandList.BeginRendering(draw));
                        DUCT_TRY(ctx.commandList.SetViewport({.width = size, .height = size}));
                        DUCT_TRY(ctx.commandList.SetScissor({.width = size, .height = size}));
                        DUCT_TRY(ctx.commandList.SetPipeline(samplePipeline.Unwrap()));
                        DUCT_TRY(ctx.commandList.SetBindGroup(0, sampleLayout.Unwrap(),
                                                              sampleGroup.Unwrap()));
                        DUCT_TRY(ctx.commandList.SetVertexBuffer(sampleBuffer));
                        const std::array<float, 4> transform{1, 1, 0, 0};
                        DUCT_TRY(ctx.commandList.PushConstants(
                            sampleLayout.Unwrap(), ShaderStageMask::Vertex, 0,
                            std::as_bytes(std::span{transform})));
                        DUCT_TRY(ctx.commandList.Draw(3));
                        return ctx.commandList.EndRendering();
                    },
                    {.hasSideEffects = true})
                .IsOk());
        ASSERT_TRUE(builder
                        .Read(sampled, ResourceState::ShaderRead,
                              fg::FrameAccessStage::FragmentShader, fg::FrameQueueIntent::Graphics)
                        .IsOk());
        ASSERT_TRUE(builder.SetColorAttachment(color, LoadOp::Clear, StoreOp::Store).IsOk());
        auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
        auto execute = graph.Execute(*device_, *commands, {});
        ASSERT_TRUE(execute.IsOk()) << execute.GetError().Message();
        auto targetInfo = device_->GetPresentationTargetInfo(target_);
        ASSERT_TRUE(targetInfo.IsOk());
        RenderingInfo presentation;
        presentation.renderWidth = targetInfo.Unwrap().width;
        presentation.renderHeight = targetInfo.Unwrap().height;
        presentation.colorAttachment.target = {
            .kind = RenderingAttachmentTargetKind::PresentationTarget,
            .presentationTarget = target_};
        presentation.colorAttachment.format = targetInfo.Unwrap().colorFormat;
        presentation.colorAttachment.finalState = ResourceState::Present;
        ASSERT_TRUE(commands->BeginRendering(presentation).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        ASSERT_TRUE(commands->End().IsOk());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
        batch_.reset();
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        ASSERT_TRUE(
            device_
                ->CopyTextureToBuffer(output.Unwrap(), readback,
                                      {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4),
                                       .width = size,
                                       .height = size})
                .IsOk());
        std::vector<std::byte> pixels(pitch * size);
        ASSERT_TRUE(device_->ReadBuffer(readback, 0, pixels).IsOk());
        const auto center = std::to_integer<int>(pixels[8 * pitch + 8 * 4]);
        const auto corner = std::to_integer<int>(pixels[0]);
        const auto cutout = std::to_integer<int>(pixels[8 * pitch + 6 * 4]);
        EXPECT_NEAR(cutout, mode == 0 ? 64 : 255, 1);
        EXPECT_EQ(corner, 255);
        EXPECT_NEAR(center, mode == 1 ? 255 : 64, 1);
    }
}

TEST_F(IndexedShadowDepth, SamplesBothIndicesWithinAWaveAndReadsTwoSelectorsInOneIndexedDraw) {
    using namespace duct::gpu_runtime;
    constexpr unsigned size = 16;
    constexpr unsigned capacity = MaterialRowHandle::kCapacity;
    const auto copyPitch = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    const auto pitch =
        static_cast<std::uint32_t>(((size * 4 + copyPitch - 1) / copyPitch) * copyPitch);
    auto made = Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(made.IsOk()) << made.GetError().Message();
    auto& gpu = made.Unwrap();
    const auto table = gpu.EnsureIndexedMaterialTable(MaterialRowHandle::kStride, capacity);
    ASSERT_TRUE(table.IsOk()) << duct::FormatError(table.GetError());
    const BindGroupLayoutEntry frameBinding{0, BindingType::UniformBuffer, ShaderStageMask::Vertex};
    const auto frameLayout = device_->CreateBindGroupLayout({.bindings = {&frameBinding, 1}});
    ASSERT_TRUE(frameLayout.IsOk()) << frameLayout.GetError().Message();
    bindGroupLayouts_.push_back(frameLayout.Unwrap());
    const std::array bindings{frameLayout.Unwrap(), table.Unwrap()};
    const auto pipelineLayout = device_->CreatePipelineLayout({.bindGroupLayouts = bindings});
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();
    layouts_.push_back(pipelineLayout.Unwrap());

    const auto texUpload = Buffer(
        {.size = pitch, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    std::array<BindlessSlotHandle, 3> dependencies;
    std::array<TextureHandle, 2> materialImages;
    for (std::uint32_t i = 0; i < 2; ++i) {
        const auto texture =
            device_->CreateTexture({.width = 2,
                                    .height = 1,
                                    .format = Format::R8G8B8A8_UNorm,
                                    .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
        ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
        textures_.push_back(texture.Unwrap());
        materialImages[i] = texture.Unwrap();
        std::vector<std::byte> source(pitch);
        source[0] = i ? std::byte{64} : std::byte{0};
        source[4] = i ? std::byte{191} : std::byte{255};
        ASSERT_TRUE(device_->WriteBuffer(texUpload, 0, source).IsOk());
        ASSERT_TRUE(
            device_
                ->CopyBufferToTexture(texUpload, texture.Unwrap(),
                                      {.bufferRowLength = pitch / 4, .width = 2, .height = 1})
                .IsOk());
        const auto slot = gpu.AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture});
        ASSERT_TRUE(slot.IsOk()) << slot.GetError().Message();
        dependencies[i] = slot.Unwrap();
        ASSERT_TRUE(gpu.UpdateBindlessSlot(dependencies[i], {.texture = texture.Unwrap()}).IsOk());
    }
    const auto nearest = gpu.AcquireSampler({});
    const auto linear =
        gpu.AcquireSampler({.minFilter = FilterMode::Linear, .magFilter = FilterMode::Linear});
    ASSERT_TRUE(nearest.IsOk()) << nearest.GetError().Message();
    ASSERT_TRUE(linear.IsOk()) << linear.GetError().Message();
    const auto samplerSlot = gpu.AllocateBindlessSlot({.kind = BindlessResourceKind::Sampler});
    ASSERT_TRUE(samplerSlot.IsOk()) << samplerSlot.GetError().Message();
    dependencies[2] = samplerSlot.Unwrap();
    ASSERT_TRUE(gpu.UpdateSamplerPair(dependencies[2], nearest.Unwrap(), linear.Unwrap()).IsOk());

    for (unsigned i = 0; i < capacity; ++i) {
        const auto row = gpu.AllocateIndexedRow();
        ASSERT_TRUE(row.IsOk()) << row.GetError().Message();
        if (i != 0 && i != capacity - 1)
            continue;
        ASSERT_EQ(row.Unwrap().index, i);
        std::array<std::uint32_t, MaterialRowHandle::kStride / sizeof(std::uint32_t)> words{};
        const float green = i == 0 ? 0.25F : 0.75F;
        std::memcpy(&words[1], &green, sizeof(green));
        words[224 / 4] = dependencies[0].index;
        words[228 / 4] = dependencies[1].index;
        words[244 / 4] = dependencies[2].index;
        ASSERT_TRUE(gpu.WriteIndexedRow(row.Unwrap(), std::as_bytes(std::span{words}), dependencies)
                        .IsOk());
    }

    std::array<ShaderHandle, 2> programs{};
    for (unsigned i = 0; i < programs.size(); ++i) {
        const bool vk = device_->GetBackend() == Backend::Vulkan;
        const auto path = std::filesystem::path(DUCT_RHI_SHADER_DIR) /
                          (std::string("indexed_material_contract") + (i == 0 ? ".vert" : ".frag") +
                           (vk ? ".spv" : ".dxil"));
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        ASSERT_TRUE(file.is_open()) << path;
        const auto length = file.tellg();
        ASSERT_GT(length, 0);
        std::vector<std::byte> bytes(static_cast<std::size_t>(length));
        file.seekg(0);
        ASSERT_TRUE(file.read(reinterpret_cast<char*>(bytes.data()), length));
        auto shader = device_->CreateShaderModule(
            {.format = vk ? ShaderBytecodeFormat::Spirv : ShaderBytecodeFormat::Dxil,
             .stage = i == 0 ? ShaderStage::Vertex : ShaderStage::Fragment,
             .bytecode = bytes});
        ASSERT_TRUE(shader.IsOk()) << duct::FormatError(shader.GetError());
        programs[i] = shader.Unwrap();
        shaders_.push_back(programs[i]);
    }
    const VertexAttributeDesc selector{.location = 4,
                                       .format = VertexFormat::UInt32,
                                       .semanticName = "TEXCOORD",
                                       .semanticIndex = 3};
    const VertexBufferLayoutDesc input{.binding = 2,
                                       .stride = sizeof(std::uint32_t),
                                       .attributes = {&selector, 1},
                                       .stepMode = VertexStepMode::PerInstance};
    constexpr auto format = Format::R8G8B8A8_UNorm;
    const auto pso = device_->CreateGraphicsPipeline({.vertexShader = programs[0],
                                                      .fragmentShader = programs[1],
                                                      .pipelineLayout = pipelineLayout.Unwrap(),
                                                      .colorAttachmentFormat = format,
                                                      .vertexBuffers = {&input, 1},
                                                      .cullMode = CullMode::None});
    ASSERT_TRUE(pso.IsOk()) << duct::FormatError(pso.GetError());
    pipelines_.push_back(pso.Unwrap());

    constexpr std::array indices{0u, 1u, 2u, 3u, 4u, 5u};
    const auto indexBuffer = Buffer({.size = sizeof(indices),
                                     .usage = BufferUsage::Index,
                                     .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(indexBuffer, 0, std::as_bytes(std::span{indices})).IsOk());
    const auto output =
        device_->CreateTexture({.width = size,
                                .height = size,
                                .format = format,
                                .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                                .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    textures_.push_back(output.Unwrap());
    const auto readback = Buffer({.size = std::uint64_t{pitch} * size,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    std::vector<std::uint8_t> pixels(std::size_t{pitch} * size);
    const auto pixel = [&](unsigned x, unsigned y, unsigned channel) {
        return pixels[std::size_t{pitch} * y + 4 * x + channel];
    };
    const auto record = [&](CommandList& commands, const IndexedVersionBuffers& buffers,
                            const IndexedVersionLease& lease, BufferHandle destination,
                            unsigned mode) -> duct::Result<void> {
        ResourceBarrierDesc barrier{.kind = ResourceBarrierKind::Buffer,
                                    .buffer = buffers.records,
                                    .before = buffers.recordsInitialized ? ResourceState::ShaderRead
                                                                         : ResourceState::Common,
                                    .after = ResourceState::CopyDst};
        DUCT_TRY(commands.TransitionResources({&barrier, 1}));
        DUCT_TRY(gpu.EncodeIndexedCopies(lease, commands));
        barrier.before = ResourceState::CopyDst;
        barrier.after = ResourceState::ShaderRead;
        DUCT_TRY(commands.TransitionResources({&barrier, 1}));
        RenderingInfo info;
        info.renderWidth = info.renderHeight = size;
        info.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                       .texture = output.Unwrap()};
        info.colorAttachment.format = format;
        info.colorAttachment.finalState = ResourceState::CopySrc;
        DUCT_TRY(commands.BeginRendering(info));
        DUCT_TRY(commands.SetViewport({.width = size, .height = size}));
        DUCT_TRY(commands.SetScissor({.width = size, .height = size}));
        DUCT_TRY(commands.SetPipeline(pso.Unwrap()));
        DUCT_TRY(commands.SetBindGroup(1, pipelineLayout.Unwrap(), lease.Group()));
        DUCT_TRY(commands.SetVertexBufferAt(
            2, gpu.IndexedSelectorBuffer(),
            mode == 0 ? 0 : std::uint64_t{capacity - 1} * sizeof(std::uint32_t)));
        DUCT_TRY(commands.SetIndexBuffer(indexBuffer));
        DUCT_TRY(commands.DrawIndexed(3, mode + 1, mode * 3));
        DUCT_TRY(commands.EndRendering());
        return commands.CopyTextureToBuffer(output.Unwrap(), destination, pitch);
    };
    for (unsigned mode = 0; mode < 2; ++mode) {
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        const auto active = device_->GetFrameResourceContext();
        ASSERT_TRUE(active.IsOk()) << active.GetError().Message();
        const auto buffers = gpu.GetIndexedVersionBuffers(active.Unwrap());
        ASSERT_TRUE(buffers.IsOk()) << buffers.GetError().Message();
        auto lease = gpu.PrepareIndexedVersion(active.Unwrap());
        ASSERT_TRUE(lease.IsOk()) << lease.GetError().Message();
        const auto recorded = record(*commands, buffers.Unwrap(), lease.Unwrap(), readback, mode);
        ASSERT_TRUE(recorded.IsOk()) << duct::FormatError(recorded.GetError());
        GpuProgressValue progress;
        ASSERT_TRUE(SubmitAndWait(*commands, &progress));
        ASSERT_TRUE(gpu.SubmitIndexedVersion(
                           std::move(lease).Unwrap(),
                           device_->GraphicsRetirementToken(progress, active.Unwrap().frameSerial))
                        .IsOk());
        ASSERT_TRUE(
            device_->ReadBuffer(readback, 0, std::as_writable_bytes(std::span{pixels})).IsOk());
        if (mode == 0) {
            constexpr int expected[2][2]{{0, 64}, {64, 96}};
            unsigned mixedPixels = 0;
            for (unsigned y = 1; y + 1 < size; ++y) {
                for (unsigned x = 1; x + 1 < size; ++x) {
                    EXPECT_NEAR(pixel(x, y, 0), expected[y & 1][x & 1], 1);
                    EXPECT_NEAR(pixel(x, y, 1), 64, 1);
                    EXPECT_EQ(pixel(x, y, 2), 0);
                    mixedPixels += pixel(x, y, 3) == 255;
                }
            }
            EXPECT_GT(mixedPixels, 0U);
            RecordProperty("pixelsWithMixedTextureAndSamplerWave", mixedPixels);
        } else {
            EXPECT_NEAR(pixel(4, 8, 1), 191, 1);
            EXPECT_EQ(pixel(4, 8, 2), 0);
            EXPECT_NEAR(pixel(12, 8, 1), 64, 1);
            EXPECT_EQ(pixel(12, 8, 2), 255);
        }
    }
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().indexedSelectorUploads, 1U);
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies, 4U);

    // Record with the old table, then replace only the logical texture slot. The old GPU
    // command list must still see its original binding, even when both frames are queued.
    const auto refinedReadback = Buffer({.size = std::uint64_t{pitch} * size,
                                         .usage = BufferUsage::TransferDst,
                                         .memoryUsage = MemoryUsage::GpuToCpu});
    const auto before = gpu.CaptureLedgerSnapshot();
    std::array<FrameResourceContext, 2> contexts{};
    for (std::size_t frame = 0; frame < contexts.size(); ++frame) {
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        const auto active = device_->GetFrameResourceContext();
        ASSERT_TRUE(active.IsOk()) << duct::FormatError(active.GetError());
        contexts[frame] = active.Unwrap();
        const auto buffers = gpu.GetIndexedVersionBuffers(contexts[frame]);
        ASSERT_TRUE(buffers.IsOk()) << duct::FormatError(buffers.GetError());
        auto lease = gpu.PrepareIndexedVersion(contexts[frame]);
        ASSERT_TRUE(lease.IsOk()) << duct::FormatError(lease.GetError());
        const auto recorded = record(*commands, buffers.Unwrap(), lease.Unwrap(),
                                     frame == 0 ? readback : refinedReadback, 0);
        ASSERT_TRUE(recorded.IsOk()) << duct::FormatError(recorded.GetError());
        if (frame == 0)
            ASSERT_TRUE(
                gpu.UpdateBindlessSlot(dependencies[0], {.texture = materialImages[1]}).IsOk());
        GpuProgressValue progress;
        ASSERT_TRUE(SubmitFixtureCommands(*commands, &progress));
        ASSERT_TRUE(gpu.SubmitIndexedVersion(
                           std::move(lease).Unwrap(),
                           device_->GraphicsRetirementToken(progress, contexts[frame].frameSerial))
                        .IsOk());
    }
    EXPECT_NE(contexts[0].frameSlot, contexts[1].frameSlot);
    ASSERT_TRUE(device_->WaitForFrameCompletion(contexts[1]).IsOk());
    const auto bytes = std::as_writable_bytes(std::span{pixels});
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, bytes).IsOk());
    EXPECT_EQ(pixel(4, 4, 0), 0);
    EXPECT_EQ(pixel(4, 5, 0), 64);
    ASSERT_TRUE(device_->ReadBuffer(refinedReadback, 0, bytes).IsOk());
    EXPECT_EQ(pixel(4, 4, 0), 64);
    EXPECT_NEAR(pixel(4, 5, 0), 96, 1);
    const auto after = gpu.CaptureLedgerSnapshot();
    EXPECT_EQ(after.indexedMaterialRowCopies, before.indexedMaterialRowCopies);
    EXPECT_EQ(after.indexedSelectorUploads, before.indexedSelectorUploads);
}

TEST_F(RhiResourceContract, CsmGatherFiltersLogicalYDownWithPerTexelReceiverDepth) {
    constexpr std::uint32_t extent = 4;
    constexpr std::array<float, extent * extent> depths{
        .125F, .375F, .625F, .25F, .5F,   .875F, .25F, .75F,
        .125F, .25F,  .5F,   .5F,  .375F, .5F,   .25F, 1.F,
    };
    const auto pitch = std::max<std::uint64_t>(
        extent * sizeof(float), device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto upload = Buffer({.size = pitch * extent,
                                .usage = BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::CpuToGpu});
    std::vector<std::byte> bytes(pitch * extent);
    for (std::uint32_t row = 0; row < extent; ++row)
        std::memcpy(bytes.data() + row * pitch, depths.data() + row * extent,
                    extent * sizeof(float));
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, bytes).IsOk());
    const auto texture =
        device_->CreateTexture({.width = extent,
                                .height = extent,
                                .format = Format::R32_SFloat,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    const auto filled = device_->CopyBufferToTexture(
        upload, texture.Unwrap(),
        {.bufferRowLength = static_cast<std::uint32_t>(pitch / sizeof(float)),
         .width = extent,
         .height = extent});
    ASSERT_TRUE(filled.IsOk()) << filled.GetError().Message();
    const auto sampler = device_->CreateSampler(
        {.addressU = AddressMode::ClampToEdge, .addressV = AddressMode::ClampToEdge});
    ASSERT_TRUE(sampler.IsOk());
    samplers_.push_back(sampler.Unwrap());

    constexpr auto backend = duct::tests::rendering::kResourceBackend;
    const auto path = std::filesystem::path(DUCT_RHI_SHADER_DIR) /
                      (backend == Backend::Vulkan ? "csm_filter.comp.spv" : "csm_filter.comp.dxil");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open()) << path;
    const auto count = file.tellg();
    ASSERT_GT(count, 0);
    std::vector<std::byte> shaderBytes(static_cast<std::size_t>(count));
    file.seekg(0);
    ASSERT_TRUE(file.read(reinterpret_cast<char*>(shaderBytes.data()), count));
    const auto shader = device_->CreateShaderModule({.format = backend == Backend::Vulkan
                                                                   ? ShaderBytecodeFormat::Spirv
                                                                   : ShaderBytecodeFormat::Dxil,
                                                     .stage = ShaderStage::Compute,
                                                     .bytecode = shaderBytes});
    ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
    shaders_.push_back(shader.Unwrap());
    const std::array entries{
        BindGroupLayoutEntry{0, BindingType::CombinedImageSampler, ShaderStageMask::Compute},
        BindGroupLayoutEntry{1, BindingType::StorageBuffer, ShaderStageMask::Compute}};
    const auto groupLayout = device_->CreateBindGroupLayout({.bindings = entries});
    ASSERT_TRUE(groupLayout.IsOk()) << groupLayout.GetError().Message();
    bindGroupLayouts_.push_back(groupLayout.Unwrap());
    const auto layout = device_->CreatePipelineLayout(
        {.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    const auto pso = device_->CreateComputePipeline(
        {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
    ASSERT_TRUE(pso.IsOk()) << pso.GetError().Message();
    computePipelines_.push_back(pso.Unwrap());

    std::array<std::array<float, 4>, 5> actual{};
    const auto output =
        Buffer({.size = sizeof(actual), .usage = BufferUsage::Storage | BufferUsage::TransferSrc});
    const auto readback = Buffer({.size = sizeof(actual),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    const auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
    ASSERT_TRUE(group.IsOk());
    bindGroups_.push_back(group.Unwrap());
    const std::array writes{
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 0,
                       .type = BindingType::CombinedImageSampler,
                       .image = {.texture = texture.Unwrap(), .sampler = sampler.Unwrap()}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 1,
                       .type = BindingType::StorageBuffer,
                       .buffer = {.buffer = output, .range = sizeof(actual), .stride = 16}},
    };
    ASSERT_TRUE(device_->UpdateBindGroup(writes).IsOk());

    namespace fg = duct::frame_graph;
    fg::Graph graph;
    auto& b = graph.GetBuilder();
    const auto image = b.ImportTexture(
        "CSM asymmetric depth fixture", texture.Unwrap(),
        {.width = extent,
         .height = extent,
         .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
         .format = Format::R32_SFloat,
         .initialState = ResourceState::ShaderRead,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .outputKind = fg::FrameOutputKind::Offscreen,
         .outputPolicy = fg::FrameOutputPolicy::SameFrame,
         .initialShaderReadStages = ShaderStageMask::Fragment | ShaderStageMask::Compute});
    const auto values =
        b.ImportBuffer("CSM sample results", output,
                       {.sizeBytes = sizeof(actual),
                        .usage = BufferUsage::Storage | BufferUsage::TransferSrc,
                        .initialState = ResourceState::Common,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    const auto destination =
        b.ImportBuffer("CSM sample readback", readback,
                       {.sizeBytes = sizeof(actual),
                        .usage = BufferUsage::TransferDst,
                        .memoryUsage = MemoryUsage::GpuToCpu,
                        .initialState = ResourceState::CopyDst,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    ASSERT_TRUE(b.BeginPass("CSM gather", fg::PassType::Compute,
                            [&](fg::ExecuteContext& c) -> duct::Result<void> {
                                DUCT_TRY(c.commandList.SetComputePipeline(pso.Unwrap()));
                                DUCT_TRY(c.commandList.SetComputeBindGroup(0, layout.Unwrap(),
                                                                           group.Unwrap()));
                                return c.commandList.Dispatch(1, 1, 1);
                            })
                    .IsOk());
    ASSERT_TRUE(b.Read(image, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                       fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.Write(values, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                        fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.BeginPass("Read CSM samples", fg::PassType::Copy,
                            [&](fg::ExecuteContext& c) {
                                return c.commandList.CopyBufferRegion(output, 0, readback, 0,
                                                                      sizeof(actual));
                            },
                            {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(b.Read(values, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.Write(destination, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const auto executed = graph.Execute(*device_, *commands, {});
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    ASSERT_TRUE(SubmitAndWait(*commands));
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, std::as_writable_bytes(std::span{actual})).IsOk());

    // Raw native gather is bottom-left, bottom-right, top-right, top-left.
    EXPECT_EQ(actual[0], (std::array{.875F, .25F, .625F, .375F}));
    EXPECT_EQ(actual[1], (std::array{.625F, .3125F, 0.F, 1.F}));
    EXPECT_FLOAT_EQ(actual[2][0], 1.F);       // The slope is exactly the stored receiver plane.
    EXPECT_NEAR(actual[2][1], .4707F, 1e-5F); // Center-only reference self-shadows.
    EXPECT_FLOAT_EQ(actual[2][2], 0.F);       // A strictly nearer plane is still a blocker.
    EXPECT_FLOAT_EQ(actual[2][3], 1.F);       // Clear is lit even past the projected far depth.
    // CSM split 10 m, last 15% blending from a blocked to an unblocked cascade.
    EXPECT_FLOAT_EQ(actual[3][0], 0.F);
    EXPECT_FLOAT_EQ(actual[3][1], .5F);
    EXPECT_FLOAT_EQ(actual[3][2], 1.F);
    EXPECT_FLOAT_EQ(actual[3][3], 1.F);
    EXPECT_FLOAT_EQ(actual[4][0], 0.F); // A near blocker must not detach at a grazing light angle.
    EXPECT_FLOAT_EQ(actual[4][1], 1.F); // The unbiased surface lies on the sampled depth plane.
}
} // namespace
