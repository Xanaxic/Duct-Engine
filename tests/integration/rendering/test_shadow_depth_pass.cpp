#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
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

TEST_F(RhiResourceContract, ShadowDepthClearsAndDrawsOpaqueAndMaskedGeometryWithoutColor) {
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
    const duct::shader::VariantKey key{
        .shader = {"scene_renderer.shadow_depth"}, .variant = "default", .entryPoint = {"main"}};
    for (const auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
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
    }
    const BindGroupLayoutEntry frameEntry{
        .binding = 0, .type = BindingType::UniformBuffer, .stages = ShaderStageMask::Vertex};
    const std::array materialEntries{BindGroupLayoutEntry{.binding = 0,
                                                          .type = BindingType::UniformBuffer,
                                                          .stages = ShaderStageMask::Fragment},
                                     BindGroupLayoutEntry{.binding = 1,
                                                          .type = BindingType::CombinedImageSampler,
                                                          .stages = ShaderStageMask::Fragment}};
    for (const auto entries :
         {std::span{&frameEntry, 1}, std::span<const BindGroupLayoutEntry>{materialEntries}}) {
        auto layout = device_->CreateBindGroupLayout({.bindings = entries});
        ASSERT_TRUE(layout.IsOk());
        bindGroupLayouts_.push_back(layout.Unwrap());
    }
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 128};
    auto layout = device_->CreatePipelineLayout(
        {.bindGroupLayouts = bindGroupLayouts_, .pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    auto group = device_->AllocateBindGroup(bindGroupLayouts_[1]);
    ASSERT_TRUE(group.IsOk());
    bindGroups_.push_back(group.Unwrap());
    const auto uniformSize = std::max<std::uint64_t>(
        224, device_->GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment);
    const auto uniform = Buffer(
        {.size = uniformSize, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
    const std::array writes{
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 0,
                       .type = BindingType::UniformBuffer,
                       .buffer = {.buffer = uniform, .range = uniformSize}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 1,
                       .type = BindingType::CombinedImageSampler,
                       .image = {.texture = albedo.Unwrap(), .sampler = sampler.Unwrap()}}};
    ASSERT_TRUE(device_->UpdateBindGroup(writes).IsOk());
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
        device_->CreateGraphicsPipeline({.vertexShader = shaders_[2],
                                         .fragmentShader = shaders_[3],
                                         .pipelineLayout = sampleLayout.Unwrap(),
                                         .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                         .vertexBuffers = std::span{&sampleVertexLayout, 1}});
    ASSERT_TRUE(samplePipeline.IsOk()) << samplePipeline.GetError().Message();
    pipelines_.push_back(samplePipeline.Unwrap());

    for (int mode = 0; mode < 3; ++mode) {
        SCOPED_TRACE(mode); // Opaque, discarded MASK, covered MASK.
        std::array<float, 56> material{};
        material[3] = mode == 1 ? 0.25F : 0.75F;
        material[12] = 0.5F;
        material[16] = material[21] = 1.0F;
        ASSERT_TRUE(device_->WriteBuffer(uniform, 0, std::as_bytes(std::span{material})).IsOk());
        GraphicsPipelineDesc desc;
        desc.vertexShader = shaders_[0];
        if (mode != 0)
            desc.fragmentShader = shaders_[1];
        desc.pipelineLayout = layout.Unwrap();
        desc.vertexBuffers = std::span{&vertexLayout, 1};
        desc.depthStencil = {.depthTestEnable = true,
                             .depthWriteEnable = true,
                             .depthCompareOp = CompareOp::Less,
                             .depthAttachmentFormat = Format::D32_SFloat};
        auto pipeline = device_->CreateGraphicsPipeline(desc);
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        pipelines_.push_back(pipeline.Unwrap());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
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
        ASSERT_TRUE(commands->SetBindGroup(1, layout.Unwrap(), group.Unwrap()).IsOk());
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
