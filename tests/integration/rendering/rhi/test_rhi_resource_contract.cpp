#include "engine/core/error/result_macros.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/packing.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_copy.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace duct::rhi;
using duct::ErrorCode;

#if defined(DUCT_RESOURCE_TEST_D3D12)
constexpr Backend kBackend = Backend::D3D12;
constexpr auto kSurface = duct::platform::WindowSurfaceIntent::NativeHandleOnly;
#else
constexpr Backend kBackend = Backend::Vulkan;
constexpr auto kSurface = duct::platform::WindowSurfaceIntent::VulkanSurface;
#endif

using duct::tests::rendering::RhiResourceContract;

auto RecordGraphicsQueueList(Device& device, std::span<const ResourceBarrierDesc> entry,
                             std::span<const ResourceBarrierDesc> transitions)
    -> duct::Result<CommandList*> {
    DUCT_TRY_ASSIGN(auto* list, device.AcquireQueueCommandList(GpuQueueClass::Graphics));
    DUCT_TRY(list->Begin());
    DUCT_TRY(list->ExpectBatchEntryStates(entry));
    for (const auto& transition : transitions)
        DUCT_TRY(list->TransitionResources(std::span{&transition, 1}));
    DUCT_TRY(list->End());
    return duct::Result<CommandList*>::Ok(list);
}

class RhiQueueBatchTexture : public RhiResourceContract {
  protected:
    void SetUp() override {
        RhiResourceContract::SetUp();
        if (HasFatalFailure())
            return;
        const auto texture =
            device_->CreateTexture({.width = 4,
                                    .height = 4,
                                    .format = Format::R8G8B8A8_UNorm,
                                    .usage = TextureUsage::TransferSrc | TextureUsage::TransferDst |
                                             TextureUsage::Sampled});
        ASSERT_TRUE(texture.IsOk()) << duct::FormatError(texture.GetError());
        textures_.push_back(texture.Unwrap());
        barrier_.texture = {.kind = RenderingAttachmentTargetKind::Texture,
                            .texture = texture.Unwrap()};
        barrier_.before =
            kBackend == Backend::D3D12 ? ResourceState::Common : ResourceState::Undefined;
        barrier_.after = ResourceState::CopyDst;
        auto init = RecordGraphicsQueueList(*device_, {}, std::span{&barrier_, 1});
        ASSERT_TRUE(init.IsOk()) << duct::FormatError(init.GetError());
        auto* list = init.Unwrap();
        const auto submitted =
            device_->SubmitQueueBatch(GpuQueueClass::Graphics, std::span{&list, 1}, {});
        ASSERT_TRUE(submitted.IsOk()) << duct::FormatError(submitted.GetError());
        ASSERT_TRUE(std::holds_alternative<QueuePoint>(submitted.Unwrap()));
        barrier_.before = ResourceState::CopyDst;
        barrier_.after = ResourceState::ShaderRead;
    }

    ResourceBarrierDesc barrier_{};
};

TEST_F(RhiQueueBatchTexture, StaleSecondListIsRejectedWithoutPublishingFirstList) {
    auto first = RecordGraphicsQueueList(*device_, {}, std::span{&barrier_, 1});
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    auto stale = RecordGraphicsQueueList(*device_, std::span{&barrier_, 1}, {});
    ASSERT_TRUE(stale.IsOk()) << duct::FormatError(stale.GetError());
    const std::array batch{first.Unwrap(), stale.Unwrap()};
    const auto rejected = device_->SubmitQueueBatch(GpuQueueClass::Graphics, batch, {});
    ASSERT_TRUE(rejected.IsErr()) << "Accepted a second list expecting the pre-batch layout";
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(device_->DiscardQueueCommandList(*first.Unwrap()).IsOk());

    // The same CopyDst expectation is still valid without the producer in front of it.
    const auto unchanged =
        device_->SubmitQueueBatch(GpuQueueClass::Graphics, std::span{batch}.subspan(1), {});
    ASSERT_TRUE(unchanged.IsOk()) << duct::FormatError(unchanged.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(unchanged.Unwrap()));
}

TEST_F(RhiQueueBatchTexture, SecondListConsumesFirstListFinalLayoutAndPublishesItsOwn) {
    auto intermediate = barrier_;
    intermediate.after = ResourceState::CopySrc;
    auto final = barrier_;
    final.before = intermediate.after;
    const std::array producer{intermediate, final};
    auto first = RecordGraphicsQueueList(*device_, {}, producer);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());

    auto consumer = barrier_;
    consumer.before = ResourceState::ShaderRead;
    consumer.after = ResourceState::CopySrc;
    auto second =
        RecordGraphicsQueueList(*device_, std::span{&consumer, 1}, std::span{&consumer, 1});
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError());
    const std::array batch{first.Unwrap(), second.Unwrap()};
    const auto submitted = device_->SubmitQueueBatch(GpuQueueClass::Graphics, batch, {});
    ASSERT_TRUE(submitted.IsOk()) << duct::FormatError(submitted.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(submitted.Unwrap()));

    consumer.before = consumer.after;
    auto probe = RecordGraphicsQueueList(*device_, std::span{&consumer, 1}, {});
    ASSERT_TRUE(probe.IsOk()) << duct::FormatError(probe.GetError());
    auto* list = probe.Unwrap();
    const auto committed =
        device_->SubmitQueueBatch(GpuQueueClass::Graphics, std::span{&list, 1}, {});
    ASSERT_TRUE(committed.IsOk()) << duct::FormatError(committed.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(committed.Unwrap()));
}

#if defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiResourceContract, QueueBatchChainsD3D12BufferStates) {
    const auto buffer =
        Buffer({.size = 64, .usage = BufferUsage::TransferSrc | BufferUsage::TransferDst});
    ASSERT_TRUE(buffer.IsValid());
    const ResourceBarrierDesc producer{.kind = ResourceBarrierKind::Buffer,
                                       .buffer = buffer,
                                       .before = ResourceState::Common,
                                       .after = ResourceState::CopyDst};
    auto first = RecordGraphicsQueueList(*device_, {}, std::span{&producer, 1});
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    auto stale = RecordGraphicsQueueList(*device_, std::span{&producer, 1}, {});
    ASSERT_TRUE(stale.IsOk()) << duct::FormatError(stale.GetError());
    const std::array staleBatch{first.Unwrap(), stale.Unwrap()};
    const auto rejected = device_->SubmitQueueBatch(GpuQueueClass::Graphics, staleBatch, {});
    ASSERT_TRUE(rejected.IsErr()) << "Accepted a second list expecting the pre-batch buffer state";
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(device_->DiscardQueueCommandList(*stale.Unwrap()).IsOk());

    auto consumer = producer;
    consumer.before = ResourceState::CopyDst;
    consumer.after = ResourceState::CopySrc;
    auto second =
        RecordGraphicsQueueList(*device_, std::span{&consumer, 1}, std::span{&consumer, 1});
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError());
    const std::array batch{first.Unwrap(), second.Unwrap()};
    const auto submitted = device_->SubmitQueueBatch(GpuQueueClass::Graphics, batch, {});
    ASSERT_TRUE(submitted.IsOk()) << duct::FormatError(submitted.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(submitted.Unwrap()));

    consumer.before = consumer.after;
    auto probe = RecordGraphicsQueueList(*device_, std::span{&consumer, 1}, {});
    ASSERT_TRUE(probe.IsOk()) << duct::FormatError(probe.GetError());
    auto* list = probe.Unwrap();
    const auto committed =
        device_->SubmitQueueBatch(GpuQueueClass::Graphics, std::span{&list, 1}, {});
    ASSERT_TRUE(committed.IsOk()) << duct::FormatError(committed.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(committed.Unwrap()));
}
#endif

TEST_F(RhiResourceContract, SetupSampledTextureImportsAsShaderReadAndSamplesInFrameGraph) {
    namespace fg = duct::frame_graph;
    constexpr std::uint32_t size = 16;
    const auto pitch = std::max<std::uint64_t>(
        size * 4, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    std::vector<std::byte> bytes(pitch * size);
    const std::array pattern{std::byte{32}, std::byte{96}, std::byte{160}, std::byte{255}};
    for (std::size_t y = 0; y < size; ++y)
        for (std::size_t x = 0; x < size; ++x)
            std::copy(pattern.begin(), pattern.end(), bytes.begin() + y * pitch + x * 4);
    const auto upload = Buffer({.size = bytes.size(),
                                .usage = BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, bytes).IsOk());
    auto source =
        device_->CreateTexture({.width = size,
                                .height = size,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    textures_.push_back(source.Unwrap());
    auto setupCopy = device_->CopyBufferToTexture(
        upload, source.Unwrap(),
        {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4), .width = size, .height = size});
    ASSERT_TRUE(setupCopy.IsOk()) << setupCopy.GetError().Message();
    auto output = device_->CreateTexture(
        {.width = size,
         .height = size,
         .format = Format::R8G8B8A8_UNorm,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled,
         .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    textures_.push_back(output.Unwrap());
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const duct::shader::VariantKey key{.shader = duct::shader::Id{"ui.imgui"},
                                       .variant = "default",
                                       .entryPoint = duct::shader::EntryPointId{"main"}};
    for (auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
        auto shader = library.Unwrap().FindVariantStage(key, stage, kBackend);
        ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
        const auto& data = shader.Unwrap();
        auto module = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = data.entryPoint.value.c_str()});
        ASSERT_TRUE(module.IsOk()) << module.GetError().Message();
        shaders_.push_back(module.Unwrap());
    }
    const BindGroupLayoutEntry binding{.binding = 0,
                                       .type = BindingType::CombinedImageSampler,
                                       .stages = ShaderStageMask::Fragment};
    auto groupLayout = device_->CreateBindGroupLayout({.bindings = std::span{&binding, 1}});
    ASSERT_TRUE(groupLayout.IsOk()) << groupLayout.GetError().Message();
    bindGroupLayouts_.push_back(groupLayout.Unwrap());
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 16};
    auto layout =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
                                       .pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    const std::array attributes{
        VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x2, .offset = 0},
        VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x2, .offset = 8},
        VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x4, .offset = 16}};
    const VertexBufferLayoutDesc vertexLayout{.stride = 32, .attributes = attributes};
    auto pipeline =
        device_->CreateGraphicsPipeline({.vertexShader = shaders_[0],
                                         .fragmentShader = shaders_[1],
                                         .pipelineLayout = layout.Unwrap(),
                                         .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                         .vertexBuffers = std::span{&vertexLayout, 1}});
    ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
    pipelines_.push_back(pipeline.Unwrap());
    const std::array<float, 24> vertices{-1, -1, .5F, .5F, 1,  1, 1,   1,   3, -1, .5F, .5F,
                                         1,  1,  1,   1,   -1, 3, .5F, .5F, 1, 1,  1,   1};
    const auto vertexBuffer = Buffer({.size = sizeof(vertices),
                                      .usage = BufferUsage::Vertex,
                                      .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(vertexBuffer, 0, std::as_bytes(std::span{vertices})).IsOk());
    auto sampler = device_->CreateSampler({});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());
    auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
    ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
    bindGroups_.push_back(group.Unwrap());
    const BindGroupWrite write{.bindGroup = group.Unwrap(),
                               .binding = 0,
                               .type = BindingType::CombinedImageSampler,
                               .image = {.texture = source.Unwrap(), .sampler = sampler.Unwrap()}};
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{&write, 1}).IsOk());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    // Also validates backend tracking; Common's implicit D3D12 promotion must not mask a stale
    // record.
    const ResourceBarrierDesc stateProof{
        .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = source.Unwrap()},
        .before = ResourceState::ShaderRead,
        .after = ResourceState::ShaderRead};
    auto state = commands->TransitionResources(std::span{&stateProof, 1});
    ASSERT_TRUE(state.IsOk()) << state.GetError().Message();
    RenderingInfo rendering;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = output.Unwrap()};
    rendering.colorAttachment.format = Format::R8G8B8A8_UNorm;
    rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
    rendering.renderWidth = rendering.renderHeight = size;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto sampled =
        builder.ImportTexture("setup_sampled", source.Unwrap(),
                              {.width = size,
                               .height = size,
                               .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
                               .format = Format::R8G8B8A8_UNorm,
                               .initialState = ResourceState::ShaderRead,
                               .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                               .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                               .outputKind = fg::FrameOutputKind::Offscreen,
                               .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    const auto target = builder.ImportTexture(
        "sample_output", output.Unwrap(),
        {.width = size,
         .height = size,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled,
         .format = Format::R8G8B8A8_UNorm,
         .initialState = ResourceState::ColorAttachment,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .outputKind = fg::FrameOutputKind::Offscreen,
         .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    ASSERT_TRUE(
        builder
            .BeginPass(
                "sample_setup_texture", fg::PassType::Graphics,
                [&](fg::ExecuteContext& context) -> duct::Result<void> {
                    auto info = rendering;
                    info.transitionPolicy = RenderingTransitionPolicy::External;
                    DUCT_TRY(context.commandList.BeginRendering(info));
                    DUCT_TRY(context.commandList.SetPipeline(pipeline.Unwrap()));
                    DUCT_TRY(context.commandList.SetViewport({.width = size, .height = size}));
                    DUCT_TRY(context.commandList.SetScissor({.width = size, .height = size}));
                    DUCT_TRY(context.commandList.SetVertexBuffer(vertexBuffer));
                    DUCT_TRY(context.commandList.SetBindGroup(0, layout.Unwrap(), group.Unwrap()));
                    const std::array<float, 4> transform{1, 1, 0, 0};
                    DUCT_TRY(
                        context.commandList.PushConstants(layout.Unwrap(), ShaderStageMask::Vertex,
                                                          0, std::as_bytes(std::span{transform})));
                    DUCT_TRY(context.commandList.Draw(3));
                    return context.commandList.EndRendering();
                },
                {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(sampled, ResourceState::ShaderRead, fg::FrameAccessStage::FragmentShader,
                          fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(builder.SetColorAttachment(target, LoadOp::Clear, StoreOp::Store).IsOk());
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto executed = graph.Execute(*device_, *commands, {});
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    auto targetInfo = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                        .presentationTarget = target_};
    rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
    rendering.colorAttachment.finalState = ResourceState::Present;
    rendering.renderWidth = targetInfo.Unwrap().width;
    rendering.renderHeight = targetInfo.Unwrap().height;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto readback = Buffer({.size = bytes.size(),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(device_
                    ->CopyTextureToBuffer(output.Unwrap(), readback,
                                          {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4),
                                           .width = size,
                                           .height = size})
                    .IsOk());
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, bytes).IsOk());
    for (std::size_t channel = 0; channel < 4; ++channel)
        EXPECT_NEAR(std::to_integer<int>(bytes[(size / 2) * pitch + (size / 2) * 4 + channel]),
                    std::to_integer<int>(pattern[channel]), 1)
            << "channel=" << channel;
}

class RhiQueueContract : public RhiResourceContract, public testing::WithParamInterface<bool> {
    void SetUp() override {
        forceSingleQueue_ = GetParam();
        RhiResourceContract::SetUp();
    }
};

TEST_P(RhiQueueContract, CopyBufferAndTextureBecomeVisibleToGraphicsWithoutHostWait) {
    constexpr std::uint32_t size = 16;
    const auto& limits = device_->GetFeatureProfile().limits;
    const auto pitch = static_cast<std::uint32_t>(
        std::max<std::uint64_t>(size * 4, limits.textureUploadRowPitchAlignment));
    std::vector<std::byte> bytes(pitch * size);
    const std::array pattern{std::byte{32}, std::byte{96}, std::byte{160}, std::byte{255}};
    for (std::size_t y = 0; y < size; ++y)
        for (std::size_t x = 0; x < size; ++x)
            std::copy(pattern.begin(), pattern.end(), bytes.begin() + y * pitch + x * 4);
    const auto topology = device_->GetQueueTopology();
    const auto copy = topology.Resolve(GpuQueueClass::Copy);
    const auto graphics = topology.Resolve(GpuQueueClass::Graphics);
    EXPECT_EQ(graphics, GpuQueueClass::Graphics);
    if (GetParam())
        EXPECT_EQ(copy, graphics);
    const auto& copyCaps = topology.channels[QueueIndex(copy)];
    ASSERT_TRUE(copyCaps.copy);
    const auto& granularity = copyCaps.imageTransferGranularity;
    std::cout << "Actual copy channel " << QueueIndex(copy) << ", granularity " << granularity[0]
              << 'x' << granularity[1] << 'x' << granularity[2] << ", timestamp bits "
              << copyCaps.timestampValidBits << '\n';

    const auto before = device_->GetLastSubmittedFrontier();
    auto* wsi = BeginCommands();
    ASSERT_NE(wsi, nullptr);
    ASSERT_TRUE(SubmitAndWait(*wsi));
    const auto after = device_->GetLastSubmittedFrontier();
    EXPECT_GT(after.values[0], before.values[0]);
    EXPECT_EQ(after.values[1], before.values[1]);
    EXPECT_EQ(after.values[2], before.values[2]);

    auto source =
        device_->CreateTexture({.width = size,
                                .height = size,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(source.IsOk()) << duct::FormatError(source.GetError());
    textures_.push_back(source.Unwrap());
    auto output =
        device_->CreateTexture({.width = size,
                                .height = size,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                                .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(output.IsOk()) << duct::FormatError(output.GetError());
    textures_.push_back(output.Unwrap());
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const duct::shader::VariantKey key{.shader = duct::shader::Id{"ui.imgui"},
                                       .variant = "default",
                                       .entryPoint = duct::shader::EntryPointId{"main"}};
    for (auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
        auto shader = library.Unwrap().FindVariantStage(key, stage, kBackend);
        ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
        const auto& data = shader.Unwrap();
        auto module = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = data.entryPoint.value.c_str()});
        ASSERT_TRUE(module.IsOk()) << module.GetError().Message();
        shaders_.push_back(module.Unwrap());
    }
    const BindGroupLayoutEntry binding{.binding = 0,
                                       .type = BindingType::CombinedImageSampler,
                                       .stages = ShaderStageMask::Fragment};
    auto groupLayout = device_->CreateBindGroupLayout({.bindings = std::span{&binding, 1}});
    ASSERT_TRUE(groupLayout.IsOk()) << groupLayout.GetError().Message();
    bindGroupLayouts_.push_back(groupLayout.Unwrap());
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 16};
    auto layout =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
                                       .pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    const std::array attributes{
        VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x2, .offset = 0},
        VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x2, .offset = 8},
        VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x4, .offset = 16}};
    const VertexBufferLayoutDesc vertexLayout{.stride = 32, .attributes = attributes};
    auto pipeline =
        device_->CreateGraphicsPipeline({.vertexShader = shaders_[0],
                                         .fragmentShader = shaders_[1],
                                         .pipelineLayout = layout.Unwrap(),
                                         .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                         .vertexBuffers = std::span{&vertexLayout, 1}});
    ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
    pipelines_.push_back(pipeline.Unwrap());
    const std::array<float, 24> vertices{-1, -1, .5F, .5F, 1,  1, 1,   1,   3, -1, .5F, .5F,
                                         1,  1,  1,   1,   -1, 3, .5F, .5F, 1, 1,  1,   1};
    const auto vertexBuffer = Buffer({.size = sizeof(vertices),
                                      .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
                                      .memoryUsage = MemoryUsage::GpuOnly});

    auto sampler = device_->CreateSampler({});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());
    auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
    ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
    bindGroups_.push_back(group.Unwrap());
    const BindGroupWrite write{.bindGroup = group.Unwrap(),
                               .binding = 0,
                               .type = BindingType::CombinedImageSampler,
                               .image = {.texture = source.Unwrap(), .sampler = sampler.Unwrap()}};
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{&write, 1}).IsOk());

    const auto readback = Buffer({.size = bytes.size(),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    const auto image = RenderingAttachmentTarget{.kind = RenderingAttachmentTargetKind::Texture,
                                                 .texture = source.Unwrap()};
    const bool vulkan = device_->GetBackend() == Backend::Vulkan;
    const bool dedicated = copy != graphics;
    const bool copyCommon = !vulkan && dedicated;
    const std::array initial{
        ResourceBarrierDesc{.texture = image,
                            .before = vulkan ? ResourceState::Undefined : ResourceState::Common,
                            .after = ResourceState::CopyDst},
        ResourceBarrierDesc{.kind = ResourceBarrierKind::Buffer,
                            .buffer = vertexBuffer,
                            .before = ResourceState::Common,
                            .after = ResourceState::CopyDst},
    };
    auto handoff = initial;
    for (auto& barrier : handoff) {
        barrier.before = ResourceState::CopyDst;
        barrier.after = vulkan ? ResourceState::CopyDst : ResourceState::Common;
        if (vulkan && dedicated) {
            barrier.releaseQueue = copy;
            barrier.acquireQueue = graphics;
        }
    }
    if (vulkan && dedicated) {
        handoff[0].after = ResourceState::ShaderRead;
        handoff[1].after = ResourceState::VertexBuffer;
    }

    const auto recordUpload = [&](CommandList& writer) -> duct::Result<void> {
        const auto ring = Buffer({.size = bytes.size() + sizeof(vertices),
                                  .usage = BufferUsage::TransferSrc,
                                  .memoryUsage = MemoryUsage::CpuToGpu,
                                  .persistentHostWrite = true});
        DUCT_TRY(device_->WriteBuffer(ring, 0, bytes));
        DUCT_TRY(device_->WriteBuffer(ring, bytes.size(), std::as_bytes(std::span{vertices})));
        DUCT_TRY(writer.Begin());
        if (!copyCommon)
            DUCT_TRY(writer.TransitionResources(initial));
        DUCT_TRY(writer.CopyBufferToTexture(ring, 0, pitch, source.Unwrap(),
                                            {.width = size, .height = size}));
        DUCT_TRY(writer.CopyBufferRegion(ring, bytes.size(), vertexBuffer, 0, sizeof(vertices)));

        if ((vulkan && dedicated) || (!vulkan && !dedicated))
            DUCT_TRY(writer.TransitionResources(handoff));
        return writer.End();
    };

    const auto encodeRead = [&](CommandList& reader) -> duct::Result<void> {
        if (vulkan && dedicated)
            DUCT_TRY(reader.TransitionResources(handoff));
        auto ready = initial;
        ready[0].before = ready[1].before = vulkan ? ResourceState::CopyDst : ResourceState::Common;
        ready[0].after = ResourceState::ShaderRead;
        ready[1].after = ResourceState::VertexBuffer;
        if (!vulkan || !dedicated)
            DUCT_TRY(reader.TransitionResources(ready));
        RenderingInfo render;
        render.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                         .texture = output.Unwrap()};
        render.colorAttachment.format = Format::R8G8B8A8_UNorm;
        render.colorAttachment.finalState = ResourceState::CopySrc;
        render.renderWidth = render.renderHeight = size;
        DUCT_TRY(reader.BeginRendering(render));
        DUCT_TRY(reader.SetPipeline(pipeline.Unwrap()));
        DUCT_TRY(reader.SetViewport({.width = size, .height = size}));
        DUCT_TRY(reader.SetScissor({.width = size, .height = size}));
        DUCT_TRY(reader.SetVertexBuffer(vertexBuffer));
        DUCT_TRY(reader.SetBindGroup(0, layout.Unwrap(), group.Unwrap()));
        const std::array<float, 4> transform{1, 1, 0, 0};
        DUCT_TRY(reader.PushConstants(layout.Unwrap(), ShaderStageMask::Vertex, 0,
                                      std::as_bytes(std::span{transform})));
        DUCT_TRY(reader.Draw(3));
        DUCT_TRY(reader.EndRendering());
        DUCT_TRY(reader.CopyTextureToBuffer(output.Unwrap(), readback, pitch));
        return duct::Result<void>::Ok();
    };
    const auto recordRead = [&](CommandList*& reader) -> duct::Result<void> {
        DUCT_TRY_ASSIGN(reader, device_->AcquireQueueCommandList(graphics));
        DUCT_TRY(reader->Begin());
        DUCT_TRY(encodeRead(*reader));
        return reader->End();
    };

    auto writerAcquire = device_->AcquireQueueCommandList(copy);
    ASSERT_TRUE(writerAcquire.IsOk()) << duct::FormatError(writerAcquire.GetError());
    auto* writer = writerAcquire.Unwrap();
    CommandList* reader = nullptr;
    CommandList* alternateReader = nullptr;
    auto point = [&]() -> duct::Result<QueuePoint> {
        DUCT_TRY(recordUpload(*writer));
        if (dedicated)
            DUCT_TRY(
                recordRead(reader)); // Record the ownership acquire before the release submits.
        if (copyCommon)
            DUCT_TRY(recordRead(alternateReader)); // An alternative must still see COMMON.
        DUCT_TRY_ASSIGN(auto uploaded, device_->SubmitQueueBatch(copy, std::span{&writer, 1}, {}));
        writer = nullptr;
        if (auto* lost = std::get_if<UntrackableSubmission>(&uploaded))
            return duct::Result<QueuePoint>::Err(std::move(*lost).TakeError());
        if (dedicated) {
            // Cancel the unsubmitted consumer; the submitted release still has to be acquired
            // by the replacement consumer using the very same source and destination states.
            DUCT_TRY(device_->DiscardQueueCommandList(*reader));
            reader = nullptr;
            if (alternateReader) {
                DUCT_TRY(device_->DiscardQueueCommandList(*alternateReader));
                alternateReader = nullptr;
            }
            EXPECT_EQ(device_->GetLastSubmittedFrontier().values[QueueIndex(graphics)],
                      after.values[QueueIndex(graphics)]);
        }
        return duct::Result<QueuePoint>::Ok(std::get<QueuePoint>(uploaded));
    }();
    if (point.IsErr()) {
        if (writer)
            (void)device_->DiscardQueueCommandList(*writer);
        if (reader)
            (void)device_->DiscardQueueCommandList(*reader);
        if (alternateReader)
            (void)device_->DiscardQueueCommandList(*alternateReader);
        FAIL() << duct::FormatError(point.GetError());
    }
    EXPECT_EQ(point.Unwrap().queue, copy);
    if (vulkan && dedicated) {
        auto prepared = recordRead(reader);
        ASSERT_TRUE(prepared.IsOk()) << duct::FormatError(prepared.GetError());
        auto missingWait = device_->SubmitQueueBatch(graphics, std::span{&reader, 1}, {});
        if (missingWait.IsErr())
            ASSERT_TRUE(device_->DiscardQueueCommandList(*reader).IsOk());
        ASSERT_TRUE(missingWait.IsErr());
        EXPECT_EQ(missingWait.GetError().Code(), duct::ErrorCode::InvalidState);
        EXPECT_EQ(device_->GetLastSubmittedFrontier().values[QueueIndex(graphics)],
                  after.values[QueueIndex(graphics)]);
    }

    auto* finalCommands = BeginCommands();
    ASSERT_NE(finalCommands, nullptr);
    auto encoded = encodeRead(*finalCommands);
    ASSERT_TRUE(encoded.IsOk()) << duct::FormatError(encoded.GetError());
    GpuProgressValue graphicsProgress;
    const auto dependencies =
        dedicated ? std::span<const QueuePoint>{&point.Unwrap(), 1} : std::span<const QueuePoint>{};
    ASSERT_TRUE(SubmitAndWait(*finalCommands, &graphicsProgress, dependencies));
    const auto need =
        Join(FrontierAt({graphics, graphicsProgress.value, device_->QueueDeviceGeneration()}),
             FrontierAt(point.Unwrap()));
    device_->WaitIdle();
    auto completed = device_->PollCompletedFrontier();
    ASSERT_TRUE(completed.IsOk()) << duct::FormatError(completed.GetError());
    EXPECT_TRUE(Completed(completed.Unwrap(), need));
    std::vector<std::byte> pixels(bytes.size());
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, pixels).IsOk());
    for (std::size_t y = 0; y < size; ++y) {
        const auto begin = y * pitch;
        EXPECT_TRUE(std::equal(pixels.begin() + begin, pixels.begin() + begin + size * 4,
                               bytes.begin() + begin))
            << "row " << y;
    }
}

INSTANTIATE_TEST_SUITE_P(NativeAndFolded, RhiQueueContract, testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                             return info.param ? "Folded" : "Native";
                         });

TEST_F(RhiResourceContract, FrameTextureUploadPreservesPixelsOutsideDestinationRegion) {
    const auto& limits = device_->GetFeatureProfile().limits;
    const auto offset = std::max<std::uint64_t>(8, limits.textureUploadOffsetAlignment);
    const auto pitch = static_cast<std::uint32_t>(
        std::max<std::uint64_t>(16, limits.textureUploadRowPitchAlignment));
    std::vector<std::byte> upload(offset + pitch * 3, std::byte{0});
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 4; ++x) {
            upload[offset + y * pitch + x * 4] = std::byte{static_cast<unsigned char>(40 + x)};
            upload[offset + y * pitch + x * 4 + 1] = std::byte{static_cast<unsigned char>(60 + y)};
            upload[offset + y * pitch + x * 4 + 3] = std::byte{255};
        }
    }
    const auto source = Buffer({.size = upload.size(),
                                .usage = BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(device_->WriteBuffer(source, 0, upload).IsOk());
    auto texture = device_->CreateTexture(
        {.width = 16,
         .height = 16,
         .format = Format::R8G8B8A8_UNorm,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferDst |
                  TextureUsage::TransferSrc | TextureUsage::Sampled,
         .optimizedClearValue = TextureOptimizedClearValue{.color = {0, 0, 1, 1}}});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    RenderingInfo rendering;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = texture.Unwrap()};
    rendering.colorAttachment.format = Format::R8G8B8A8_UNorm;
    rendering.colorAttachment.clearColor = {0, 0, 1, 1};
    rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
    rendering.renderWidth = rendering.renderHeight = 16;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    const ResourceBarrierDesc barrier{.texture = rendering.colorAttachment.target,
                                      .before = ResourceState::ColorAttachment,
                                      .after = ResourceState::CopyDst};
    ASSERT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
    auto copy = commands->CopyBufferToTexture(
        source, offset, pitch, texture.Unwrap(),
        {.destinationOffsetX = 3, .destinationOffsetY = 5, .width = 4, .height = 3});
    ASSERT_TRUE(copy.IsOk()) << copy.GetError().Message();
    auto targetInfo = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                        .presentationTarget = target_};
    rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
    rendering.colorAttachment.finalState = ResourceState::Present;
    rendering.renderWidth = targetInfo.Unwrap().width;
    rendering.renderHeight = targetInfo.Unwrap().height;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
    const auto readPitch = std::max<std::uint64_t>(64, limits.bufferCopyRowPitchAlignment);
    const auto readback = Buffer({.size = readPitch * 16,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    auto copied = device_->CopyTextureToBuffer(
        texture.Unwrap(), readback,
        {.bufferRowLength = static_cast<std::uint32_t>(readPitch / 4), .width = 16, .height = 16});
    ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
    std::vector<std::byte> pixels(readPitch * 16);
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, pixels).IsOk());
    for (std::size_t y = 0; y < 16; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            const bool inside = x >= 3 && x < 7 && y >= 5 && y < 8;
            const std::array expected =
                inside ? std::array{std::byte{static_cast<unsigned char>(40 + x - 3)},
                                    std::byte{static_cast<unsigned char>(60 + y - 5)}, std::byte{0},
                                    std::byte{255}}
                       : std::array{std::byte{0}, std::byte{0}, std::byte{255}, std::byte{255}};
            for (std::size_t channel = 0; channel < 4; ++channel) {
                EXPECT_EQ(pixels[y * readPitch + x * 4 + channel], expected[channel])
                    << "x=" << x << " y=" << y << " channel=" << channel;
            }
        }
    }
}

TEST_F(RhiResourceContract, FrameTextureUploadRejectsMisalignedSourceLayout) {
    const auto source = Buffer(
        {.size = 4096, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    auto texture = device_->CreateTexture({.width = 8,
                                           .height = 8,
                                           .format = Format::R8G8B8A8_UNorm,
                                           .usage = TextureUsage::TransferDst});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const TextureCopyRegion region{.width = 4, .height = 2};
    ExpectInvalid(commands->CopyBufferToTexture(source, 1, 256, texture.Unwrap(), region));
    ExpectInvalid(commands->CopyBufferToTexture(source, 0, 17, texture.Unwrap(), region));
#if defined(DUCT_RESOURCE_TEST_D3D12)
    ExpectInvalid(commands->CopyBufferToTexture(source, 4, 256, texture.Unwrap(), region));
    ExpectInvalid(commands->CopyBufferToTexture(source, 0, 16, texture.Unwrap(), region));
#endif
}

TEST_F(RhiResourceContract, WireframeFillLeavesTriangleInteriorClear) {
    const bool supportsWireframe = device_->GetFeatureProfile().supportsWireframeFill;

    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const duct::shader::VariantKey key{.shader = duct::shader::Id{"forward.indexed_object_mask"},
                                       .variant = "default",
                                       .entryPoint = duct::shader::EntryPointId{"main"}};
    for (auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
        auto package = library.Unwrap().FindVariantStage(key, stage, kBackend);
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        const auto& data = package.Unwrap();
        auto shader = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = data.entryPoint.value.c_str()});
        ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
        shaders_.push_back(shader.Unwrap());
    }
    const std::array matrices{duct::math::float4x4::Identity(), duct::math::float4x4::Identity()};
    static_assert(sizeof(matrices) == 128);
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = sizeof(matrices)};
    auto layout = device_->CreatePipelineLayout({.pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());

    const VertexAttributeDesc attribute{.format = VertexFormat::Float32x3};
    const VertexBufferLayoutDesc vertexLayout{.stride = 3 * sizeof(float),
                                              .attributes = std::span{&attribute, 1}};
    GraphicsPipelineDesc pipelineDesc{.vertexShader = shaders_[0],
                                      .fragmentShader = shaders_[1],
                                      .pipelineLayout = layout.Unwrap(),
                                      .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                      .vertexBuffers = std::span{&vertexLayout, 1},
                                      .fillMode = FillMode::Wireframe};
    if (!supportsWireframe) {
        auto rejected = device_->CreateGraphicsPipeline(pipelineDesc);
        ASSERT_TRUE(rejected.IsErr());
        ASSERT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
        ASSERT_NE(rejected.GetError().Message().find("Wireframe"), std::string_view::npos);
        GTEST_SKIP() << BackendName(kBackend) << " device does not enable wireframe fill";
    }
    for (FillMode mode : {FillMode::Solid, FillMode::Wireframe}) {
        pipelineDesc.fillMode = mode;
        auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        pipelines_.push_back(pipeline.Unwrap());
    }
    const std::array<float, 9> vertices{-0.8F, -0.8F, 0.5F, 0.8F, -0.8F, 0.5F, 0.0F, 0.8F, 0.5F};
    const auto vertexBuffer = Buffer({.size = sizeof(vertices),
                                      .usage = BufferUsage::Vertex,
                                      .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(vertexBuffer.IsValid());
    auto written = device_->WriteBuffer(vertexBuffer, 0, std::as_bytes(std::span{vertices}));
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();

    constexpr std::uint32_t kExtent = 128;
    auto texture = device_->CreateTexture(
        {.width = kExtent,
         .height = kExtent,
         .format = Format::R8G8B8A8_UNorm,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
         .optimizedClearValue = TextureOptimizedClearValue{.color = {0.0F, 0.0F, 1.0F, 1.0F}}});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    const auto alignment = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    const auto rowBytes = (kExtent * 4 + alignment - 1) / alignment * alignment;
    const auto readback = Buffer({.size = rowBytes * kExtent,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(readback.IsValid());
    std::array<std::size_t, 2> shadedPixels{};
    std::array<std::array<std::byte, 4>, 2> centers{};
    for (std::size_t mode = 0; mode < pipelines_.size(); ++mode) {
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        RenderingInfo rendering;
        rendering.colorAttachment.format = Format::R8G8B8A8_UNorm;
        rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                            .texture = texture.Unwrap()};
        rendering.colorAttachment.loadOp = LoadOp::Clear;
        rendering.colorAttachment.storeOp = StoreOp::Store;
        rendering.colorAttachment.clearColor = {0.0F, 0.0F, 1.0F, 1.0F};
        rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
        rendering.renderWidth = kExtent;
        rendering.renderHeight = kExtent;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->SetPipeline(pipelines_[mode]).IsOk());
        ASSERT_TRUE(commands->SetViewport({.width = kExtent, .height = kExtent}).IsOk());
        ASSERT_TRUE(commands->SetScissor({.width = kExtent, .height = kExtent}).IsOk());
        ASSERT_TRUE(commands->SetVertexBuffer(vertexBuffer).IsOk());
        ASSERT_TRUE(commands
                        ->PushConstants(layout.Unwrap(), ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{matrices}))
                        .IsOk());
        ASSERT_TRUE(commands->Draw(3).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());

        auto targetInfo = device_->GetPresentationTargetInfo(target_);
        ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
        rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = targetInfo.Unwrap().width;
        rendering.renderHeight = targetInfo.Unwrap().height;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        ASSERT_TRUE(commands->End().IsOk());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
        batch_.reset();
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
        device_->WaitIdle();

        auto copied = device_->CopyTextureToBuffer(
            texture.Unwrap(), readback,
            {.bufferRowLength = static_cast<std::uint32_t>(rowBytes / 4),
             .width = kExtent,
             .height = kExtent,
             .depth = 1});
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
        std::vector<std::byte> pixels(rowBytes * kExtent);
        auto read = device_->ReadBuffer(readback, 0, pixels);
        ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
        const auto center = rowBytes * (kExtent / 2) + 4 * (kExtent / 2);
        for (std::size_t channel = 0; channel < 4; ++channel) {
            centers[mode][channel] = pixels[center + channel];
        }
        for (std::size_t y = 0; y < kExtent; ++y) {
            for (std::size_t x = 0; x < kExtent; ++x) {
                if (pixels[y * rowBytes + x * 4] == std::byte{255}) {
                    ++shadedPixels[mode];
                }
            }
        }
    }
    const std::array red{std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}};
    const std::array blue{std::byte{0}, std::byte{0}, std::byte{255}, std::byte{255}};
    EXPECT_EQ(centers[0], red);
    EXPECT_EQ(centers[1], blue);
    EXPECT_GT(shadedPixels[1], 0U);
    EXPECT_LT(shadedPixels[1] * 4, shadedPixels[0]);
}

TEST_F(RhiResourceContract, CullAndFrontFaceClassifyTheSameCounterClockwiseTriangle) {
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const duct::shader::VariantKey key{.shader = duct::shader::Id{"forward.indexed_object_mask"},
                                       .variant = "default",
                                       .entryPoint = duct::shader::EntryPointId{"main"}};
    for (auto stage : {duct::shader::Stage::Vertex, duct::shader::Stage::Fragment}) {
        auto package = library.Unwrap().FindVariantStage(key, stage, kBackend);
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        const auto& data = package.Unwrap();
        auto shader = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = stage == duct::shader::Stage::Vertex
                                                                ? ShaderStage::Vertex
                                                                : ShaderStage::Fragment,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = data.entryPoint.value.c_str()});
        ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
        shaders_.push_back(shader.Unwrap());
    }
    auto projection =
        duct::math::float4x4::TryPerspective(duct::math::kPi / 2.0F, 1.0F, 0.1F, 10.0F);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    // CCW in the authored XY plane, facing the camera at the origin. Use the product
    // logical projection and the shader's existing D3D12 clip-space adapter on both backends.
    const std::array matrices{projection.Unwrap(), duct::math::float4x4::Identity()};
    static_assert(sizeof(matrices) == 128);
    const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = sizeof(matrices)};
    auto layout = device_->CreatePipelineLayout({.pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());

    const VertexAttributeDesc attribute{.format = VertexFormat::Float32x3};
    const VertexBufferLayoutDesc vertexLayout{.stride = 3 * sizeof(float),
                                              .attributes = std::span{&attribute, 1}};
    GraphicsPipelineDesc pipelineDesc{.vertexShader = shaders_[0],
                                      .fragmentShader = shaders_[1],
                                      .pipelineLayout = layout.Unwrap(),
                                      .colorAttachmentFormat = Format::R8G8B8A8_UNorm,
                                      .vertexBuffers = std::span{&vertexLayout, 1},
                                      .fillMode = FillMode::Solid};
    struct RasterizationCase {
        CullMode cull;
        FrontFace front;
        bool visible;
    };
    constexpr std::array cases{
        RasterizationCase{CullMode::None, FrontFace::CounterClockwise, true},
        RasterizationCase{CullMode::Back, FrontFace::CounterClockwise, true},
        RasterizationCase{CullMode::Front, FrontFace::CounterClockwise, false},
        RasterizationCase{CullMode::Back, FrontFace::Clockwise, false},
    };
    for (const auto& state : cases) {
        pipelineDesc.cullMode = state.cull;
        pipelineDesc.frontFace = state.front;
        auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        pipelines_.push_back(pipeline.Unwrap());
    }
    const std::array<float, 9> vertices{-0.8F, -0.8F, -1.0F, 0.8F, -0.8F, -1.0F, 0.0F, 0.8F, -1.0F};
    const auto vertexBuffer = Buffer({.size = sizeof(vertices),
                                      .usage = BufferUsage::Vertex,
                                      .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(vertexBuffer.IsValid());
    auto written = device_->WriteBuffer(vertexBuffer, 0, std::as_bytes(std::span{vertices}));
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();

    constexpr std::uint32_t kExtent = 128;
    auto texture = device_->CreateTexture(
        {.width = kExtent,
         .height = kExtent,
         .format = Format::R8G8B8A8_UNorm,
         .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
         .optimizedClearValue = TextureOptimizedClearValue{.color = {0.0F, 0.0F, 1.0F, 1.0F}}});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    const auto alignment = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    const auto rowBytes = (kExtent * 4 + alignment - 1) / alignment * alignment;
    const auto readback = Buffer({.size = rowBytes * kExtent,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(readback.IsValid());
    std::array<std::array<std::byte, 4>, cases.size()> centers{};
    for (std::size_t mode = 0; mode < pipelines_.size(); ++mode) {
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        RenderingInfo rendering;
        rendering.colorAttachment.format = Format::R8G8B8A8_UNorm;
        rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                            .texture = texture.Unwrap()};
        rendering.colorAttachment.loadOp = LoadOp::Clear;
        rendering.colorAttachment.storeOp = StoreOp::Store;
        rendering.colorAttachment.clearColor = {0.0F, 0.0F, 1.0F, 1.0F};
        rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
        rendering.renderWidth = kExtent;
        rendering.renderHeight = kExtent;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->SetPipeline(pipelines_[mode]).IsOk());
        ASSERT_TRUE(commands->SetViewport({.width = kExtent, .height = kExtent}).IsOk());
        ASSERT_TRUE(commands->SetScissor({.width = kExtent, .height = kExtent}).IsOk());
        ASSERT_TRUE(commands->SetVertexBuffer(vertexBuffer).IsOk());
        ASSERT_TRUE(commands
                        ->PushConstants(layout.Unwrap(), ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{matrices}))
                        .IsOk());
        ASSERT_TRUE(commands->Draw(3).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());

        auto targetInfo = device_->GetPresentationTargetInfo(target_);
        ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
        rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = targetInfo.Unwrap().width;
        rendering.renderHeight = targetInfo.Unwrap().height;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        ASSERT_TRUE(commands->End().IsOk());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
        batch_.reset();
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
        device_->WaitIdle();

        auto copied = device_->CopyTextureToBuffer(
            texture.Unwrap(), readback,
            {.bufferRowLength = static_cast<std::uint32_t>(rowBytes / 4),
             .width = kExtent,
             .height = kExtent,
             .depth = 1});
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
        std::vector<std::byte> pixels(rowBytes * kExtent);
        auto read = device_->ReadBuffer(readback, 0, pixels);
        ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
        const auto center = rowBytes * (kExtent / 2) + 4 * (kExtent / 2);
        for (std::size_t channel = 0; channel < 4; ++channel) {
            centers[mode][channel] = pixels[center + channel];
        }
    }
    const std::array red{std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}};
    const std::array blue{std::byte{0}, std::byte{0}, std::byte{255}, std::byte{255}};
    for (std::size_t i = 0; i < cases.size(); ++i) {
        EXPECT_EQ(centers[i], cases[i].visible ? red : blue)
            << "backend=" << BackendName(kBackend) << " case=" << i;
    }
}

TEST_F(RhiResourceContract, TrackingFailureDrainPrecedesObserverCleanupAfterRealSubmission) {
    auto texture = device_->CreateTexture({.width = 64,
                                           .height = 64,
                                           .format = Format::R8G8B8A8_UNorm,
                                           .usage = TextureUsage::ColorAttachment,
                                           .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    RenderingInfo rendering;
    rendering.colorAttachment.format = Format::R8G8B8A8_UNorm;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = texture.Unwrap()};
    rendering.colorAttachment.loadOp = LoadOp::Clear;
    rendering.colorAttachment.storeOp = StoreOp::Store;
    rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
    rendering.renderWidth = 64;
    rendering.renderHeight = 64;
    auto began = commands->BeginRendering(rendering);
    ASSERT_TRUE(began.IsOk()) << began.GetError().Message();
    ASSERT_TRUE(commands->EndRendering().IsOk());
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                        .presentationTarget = target_};
    rendering.colorAttachment.finalState = ResourceState::Present;
    auto targetInfo = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
    rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
    began = commands->BeginRendering(rendering);
    ASSERT_TRUE(began.IsOk()) << began.GetError().Message();
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
    const auto progress = device_->GetLastSubmittedGpuProgress();
    ASSERT_TRUE(progress.IsValid());
    ASSERT_FALSE(device_->IsDeviceLost());

    // Inject a tracking failure at the shared production notification boundary, while the
    // actual device remains healthy. The backend drain uses the real native queue here.
    DeviceLostObserverRegistry terminal;
    std::string events = "submit;";
    auto observer = terminal.Register([&](const DeviceLostInfo&) {
        EXPECT_TRUE(device_->IsGpuProgressRetired(progress));
        device_->DestroyTexture(texture.Unwrap());
        textures_.clear();
        events += "release;";
    });
    ASSERT_TRUE(observer.IsOk());
    terminal.NotifyAfterGpuDrain({.message = "submitted work lost tracking"}, [&]() {
        EXPECT_FALSE(terminal.HasDeviceLost());
        device_->WaitIdle();
        EXPECT_FALSE(device_->IsDeviceLost());
        events += "drain;";
        return duct::Result<void>::Ok();
    });
    EXPECT_EQ(events, "submit;drain;release;");
}

TEST_F(RhiResourceContract, RejectsUnknownBufferUsageAndMemoryDomain) {
    BufferDesc desc{.size = 256, .usage = static_cast<BufferUsage>(1U << 31)};
    ExpectInvalid(device_->CreateBuffer(desc));
    desc.usage = BufferUsage::Vertex;
    desc.memoryUsage = static_cast<MemoryUsage>(255);
    ExpectInvalid(device_->CreateBuffer(desc));
}

TEST_F(RhiResourceContract, RejectsUnknownSamplerEnumsBeforeNativeCreation) {
    SamplerDesc desc;
    desc.minFilter = static_cast<FilterMode>(255);
    ExpectInvalid(device_->CreateSampler(desc));
    desc = {};
    desc.addressV = static_cast<AddressMode>(255);
    ExpectInvalid(device_->CreateSampler(desc));
    desc = {};
    desc.compareOp = static_cast<CompareOp>(255);
    ExpectInvalid(device_->CreateSampler(desc));
}

TEST_F(RhiResourceContract, RejectsNonFiniteSamplerParameters) {
    for (float value :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        SamplerDesc desc;
        desc.maxAnisotropy = value;
        ExpectInvalid(device_->CreateSampler(desc));
        desc = {};
        desc.mipLodBias = value;
        ExpectInvalid(device_->CreateSampler(desc));
    }
}

TEST_F(RhiResourceContract, CreatesAnisotropicSamplerWithEnabledNativeFeature) {
    auto sampler = device_->CreateSampler(SamplerDesc{.maxAnisotropy = 2.0f});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());
}

TEST_F(RhiResourceContract, ExposesExecutableSamplerAnisotropyLimit) {
    const auto limit = device_->GetFeatureProfile().limits.maxSamplerAnisotropy;
    EXPECT_GE(limit, 1.0F);
    EXPECT_TRUE(std::isfinite(limit));
    RecordProperty("maxSamplerAnisotropy", std::to_string(limit));
    auto sampler = device_->CreateSampler(SamplerDesc{.maxAnisotropy = (std::min)(16.0F, limit)});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());
}

TEST_F(RhiResourceContract, RejectsBufferUsageAndRangeBeforeNativeCommand) {
    const auto copy = Buffer({.size = 256, .usage = BufferUsage::TransferSrc});
    const auto draw = Buffer({.size = 256, .usage = BufferUsage::Vertex | BufferUsage::Index});
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    ExpectInvalid(commands->SetIndexBuffer(copy, 0));
    ExpectInvalid(commands->SetIndexBuffer(draw, 256));
    ExpectInvalid(commands->SetIndexBuffer(draw, 1));
    EXPECT_TRUE(commands->SetIndexBuffer(draw, 0).IsOk());
#if !defined(DUCT_RESOURCE_TEST_D3D12)
    // D3D12 obtains vertex stride from a bound pipeline; its draw gate covers that path.
    ExpectInvalid(commands->SetVertexBuffer(copy, 0));
    ExpectInvalid(commands->SetVertexBuffer(draw, 256));
    EXPECT_TRUE(commands->SetVertexBuffer(draw, 0).IsOk());
#endif
}

TEST_F(RhiResourceContract, RejectsStaleBufferGenerationAfterSlotReuse) {
    auto old = device_->CreateBuffer({.size = 256, .usage = BufferUsage::Index});
    ASSERT_TRUE(old.IsOk()) << old.GetError().Message();
    device_->DestroyBuffer(old.Unwrap());
    const auto current = Buffer({.size = 256, .usage = BufferUsage::Index});
    EXPECT_NE(current, old.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    ExpectInvalid(commands->SetIndexBuffer(old.Unwrap(), 0));
    EXPECT_TRUE(commands->SetIndexBuffer(current, 0).IsOk());
}

TEST_F(RhiResourceContract, RejectsInvalidViewportBeforeNativeCommand) {
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    Viewport viewport{.width = 64, .height = 64};
    viewport.width = std::numeric_limits<float>::quiet_NaN();
    ExpectInvalid(commands->SetViewport(viewport));
    viewport.width = 64;
    viewport.maxDepth = 2.0f;
    ExpectInvalid(commands->SetViewport(viewport));
    viewport.maxDepth = 1.0f;
    EXPECT_TRUE(commands->SetViewport(viewport).IsOk());
}

TEST_F(RhiResourceContract, InvalidLaterCopyLeavesDestinationBytesUntouched) {
    const auto source = Buffer(
        {.size = 256, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    const auto destination = Buffer(
        {.size = 256, .usage = BufferUsage::TransferDst, .memoryUsage = MemoryUsage::GpuToCpu});
    std::array<std::byte, 256> initial{};
    ASSERT_TRUE(device_->WriteBuffer(source, 0, initial).IsOk());
    ASSERT_TRUE(device_->CopyBuffer(source, destination, 0, 0, initial.size()).IsOk());
    std::array<std::byte, 256> changed;
    changed.fill(std::byte{0x4a});
    ASSERT_TRUE(device_->WriteBuffer(source, 0, changed).IsOk());
    const std::array<BlockingCopyCommand, 2> copies{
        BlockingBufferCopy{.src = source, .dst = destination, .size = 256},
        BlockingBufferCopy{.src = source, .dst = destination, .dstOffset = 256, .size = 1}};
    ExpectInvalid(device_->ExecuteBlockingCopyBatch(copies));
    std::array<std::byte, 256> readback;
    ASSERT_TRUE(device_->ReadBuffer(destination, 0, readback).IsOk());
    EXPECT_EQ(readback, initial);
    auto copied = device_->ExecuteBlockingCopyBatch(std::span{copies}.first(1));
    ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
    EXPECT_EQ(copied.Unwrap().copyOperationCount, 1U);
    ASSERT_TRUE(device_->ReadBuffer(destination, 0, readback).IsOk());
    EXPECT_EQ(readback, changed);
}

TEST_F(RhiResourceContract, TextureArrayWithMipChainCreatesAndReleasesCleanly) {
    auto texture = device_->CreateTexture({.width = 8,
                                           .height = 8,
                                           .mipLevels = 4,
                                           .arrayLayers = 2,
                                           .format = Format::R8G8B8A8_UNorm});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    const auto info = device_->GetTextureInfo(texture.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_EQ(info.Unwrap().mipLevels, 4U);
    EXPECT_EQ(info.Unwrap().arrayLayers, 2U);
}

TEST_F(RhiResourceContract, IndependentDepthSamplerArrayWritesEveryElementAndRejectsOverflow) {
    const BindGroupLayoutEntry entry{.binding = 1,
                                     .type = BindingType::CombinedImageSampler,
                                     .stages = ShaderStageMask::Fragment,
                                     .count = 4};
    auto layout = device_->CreateBindGroupLayout({.bindings = std::span{&entry, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    bindGroupLayouts_.push_back(layout.Unwrap());
    auto group = device_->AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
    bindGroups_.push_back(group.Unwrap());
    auto sampler = device_->CreateSampler({.minFilter = FilterMode::Linear,
                                           .magFilter = FilterMode::Linear,
                                           .compareOp = CompareOp::LessOrEqual,
                                           .enableCompare = true});
    ASSERT_TRUE(sampler.IsOk());
    samplers_.push_back(sampler.Unwrap());
    std::array<BindGroupWrite, 4> writes{};
    for (std::uint32_t i = 0; i < writes.size(); ++i) {
        auto texture = device_->CreateTexture(
            {.width = 8,
             .height = 8,
             .format = Format::D32_SFloat,
             .usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled});
        ASSERT_TRUE(texture.IsOk());
        textures_.push_back(texture.Unwrap());
        writes[i] = {.bindGroup = group.Unwrap(),
                     .binding = 1,
                     .arrayElement = i,
                     .type = BindingType::CombinedImageSampler,
                     .image = {.texture = texture.Unwrap(), .sampler = sampler.Unwrap()}};
    }
    const auto groupLayout = layout.Unwrap();
    auto pipelineLayout =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&groupLayout, 1}});
    ASSERT_TRUE(pipelineLayout.IsOk());
    layouts_.push_back(pipelineLayout.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{writes.data(), 3}).IsOk());
    ExpectInvalid(commands->SetBindGroup(0, pipelineLayout.Unwrap(), group.Unwrap()));
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{&writes[3], 1}).IsOk());
    auto overflow = writes.back();
    overflow.arrayElement = 4;
    ExpectInvalid(device_->UpdateBindGroup(std::span{&overflow, 1}));
    // The rejected batch must leave all initialized elements usable.
    ASSERT_TRUE(device_->UpdateBindGroup(std::span{&writes[2], 1}).IsOk());
    EXPECT_TRUE(commands->SetBindGroup(0, pipelineLayout.Unwrap(), group.Unwrap()).IsOk());
}

TEST_F(RhiResourceContract, UniformDescriptorRejectsMisalignedOffset) {
    const auto uniform =
        Buffer({.size = 512, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
    const BindGroupLayoutEntry entry{
        .binding = 0, .type = BindingType::UniformBuffer, .stages = ShaderStageMask::Vertex};
    auto layout = device_->CreateBindGroupLayout({.bindings = std::span{&entry, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    auto group = device_->AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
    BindGroupWrite write{.bindGroup = group.Unwrap(),
                         .buffer = {.buffer = uniform, .offset = 1, .range = 256}};
    ExpectInvalid(device_->UpdateBindGroup(std::span{&write, 1}));
    write.buffer.offset = 0;
    EXPECT_TRUE(device_->UpdateBindGroup(std::span{&write, 1}).IsOk());
    device_->FreeBindGroup(group.Unwrap());
    device_->DestroyBindGroupLayout(layout.Unwrap());
}

TEST_F(RhiResourceContract, TextureBarrierRejectsPartialRange) {
    auto texture =
        device_->CreateTexture({.width = 8,
                                .height = 8,
                                .mipLevels = 4,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::TransferDst | TextureUsage::Sampled});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    ResourceBarrierDesc barrier{
        .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = texture.Unwrap()},
        .textureRange = {.baseMipLevel = 1, .mipLevelCount = 1},
        .before = ResourceState::Common,
        .after = ResourceState::CopyDst};
    ExpectInvalid(commands->TransitionResources(std::span{&barrier, 1}));
    barrier.textureRange = {};
    EXPECT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
}

#if !defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiResourceContract, SingleTextureUploadPreservesPaddedRows) {
    constexpr std::uint32_t kWidth = 17;
    constexpr std::uint32_t kHeight = 3;
    constexpr std::uint32_t kRowPixels = 32;
    constexpr std::uint32_t kImageRows = 5;
    constexpr std::size_t kPixelBytes = 4;
    constexpr std::size_t kOffset = 16;
    std::vector<std::byte> expected(kWidth * kHeight * kPixelBytes);
    std::vector<std::byte> padded(kOffset + kRowPixels * kImageRows * kPixelBytes, std::byte{0xCD});
    for (std::size_t y = 0; y < kHeight; ++y) {
        for (std::size_t x = 0; x < kWidth * kPixelBytes; ++x) {
            const auto value = std::byte((y * 83 + x) & 0xFF);
            expected[y * kWidth * kPixelBytes + x] = value;
            padded[kOffset + y * kRowPixels * kPixelBytes + x] = value;
        }
    }
    for (auto extraUsage : {TextureUsage::None, TextureUsage::Sampled}) {
        auto texture = device_->CreateTexture(
            {.width = kWidth,
             .height = kHeight,
             .format = Format::R8G8B8A8_UNorm,
             .usage = TextureUsage::TransferSrc | TextureUsage::TransferDst | extraUsage});
        ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
        textures_.push_back(texture.Unwrap());
        const auto upload = Buffer({.size = padded.size(),
                                    .usage = BufferUsage::TransferSrc,
                                    .memoryUsage = MemoryUsage::CpuToGpu});
        ASSERT_TRUE(device_->WriteBuffer(upload, 0, padded).IsOk());
        BufferTextureCopyRegion region;
        region.bufferOffset = kOffset;
        region.bufferRowLength = kRowPixels;
        region.bufferImageHeight = kImageRows;
        region.width = kWidth;
        region.height = kHeight;
        region.depth = 1;
        auto copied = device_->CopyBufferToTexture(upload, texture.Unwrap(), region);
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();

        const auto readback = Buffer({.size = expected.size(),
                                      .usage = BufferUsage::TransferDst,
                                      .memoryUsage = MemoryUsage::GpuToCpu});
        region.bufferOffset = 0;
        region.bufferRowLength = 0;
        region.bufferImageHeight = 0;
        ASSERT_TRUE(device_->CopyTextureToBuffer(texture.Unwrap(), readback, region).IsOk());
        std::vector<std::byte> actual(expected.size());
        ASSERT_TRUE(device_->ReadBuffer(readback, 0, actual).IsOk());
        EXPECT_EQ(actual, expected);
    }
}

TEST_F(RhiResourceContract, RejectedBarrierBatchKeepsPendingTextureLayoutsUnchanged) {
    const TextureDesc desc{.width = 8,
                           .height = 8,
                           .format = Format::R8G8B8A8_UNorm,
                           .usage = TextureUsage::TransferSrc | TextureUsage::TransferDst |
                                    TextureUsage::Sampled};
    auto source = device_->CreateTexture(desc);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    textures_.push_back(source.Unwrap());
    auto destination = device_->CreateTexture(desc);
    ASSERT_TRUE(destination.IsOk()) << destination.GetError().Message();
    textures_.push_back(destination.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const RenderingAttachmentTarget sourceTarget{.kind = RenderingAttachmentTargetKind::Texture,
                                                 .texture = source.Unwrap()};
    const std::array initial{
        ResourceBarrierDesc{.texture = sourceTarget, .after = ResourceState::CopySrc},
        ResourceBarrierDesc{.texture = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = destination.Unwrap()},
                            .after = ResourceState::CopyDst}};
    ASSERT_TRUE(commands->TransitionResources(initial).IsOk());
    // A later batch must see frame history first, then its own most recent transition.
    const std::array roundTrip{
        ResourceBarrierDesc{.texture = sourceTarget, .after = ResourceState::CopyDst},
        ResourceBarrierDesc{.texture = sourceTarget, .after = ResourceState::CopySrc}};
    ASSERT_TRUE(commands->TransitionResources(roundTrip).IsOk());
    const std::array barriers{
        ResourceBarrierDesc{.texture = sourceTarget,
                            .before = ResourceState::CopySrc,
                            .after = ResourceState::CopyDst},
        ResourceBarrierDesc{.texture = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = destination.Unwrap()},
                            .textureRange = {.baseMipLevel = 1, .mipLevelCount = 1},
                            .before = ResourceState::CopyDst,
                            .after = ResourceState::CopySrc}};
    ExpectInvalid(commands->TransitionResources(barriers));
    // Copy requires the original CopySrc/CopyDst states. A published half-batch rejects it.
    auto copy =
        commands->CopyTextureRegion(sourceTarget, destination.Unwrap(), {.width = 8, .height = 8});
    EXPECT_TRUE(copy.IsOk()) << copy.GetError().Message();
}

TEST_F(RhiResourceContract, BufferAliasBarrierUsesResourceRelativeRange) {
    const BufferDesc bufferDesc{.size = 256, .usage = BufferUsage::TransferDst};
    auto requirements =
        device_->GetPlacedBufferRequirements(bufferDesc, GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(requirements.IsOk()) << requirements.GetError().Message();
    const auto req = requirements.Unwrap();
    const auto offset = req.requiredAllocationAlignment;
    auto backingDesc =
        MakeBackingBlockDesc(req, offset + req.requiredAllocationSize, "alias backing");
    ASSERT_TRUE(backingDesc.IsOk()) << backingDesc.GetError().Message();
    auto backing = device_->AllocateBackingBlock(backingDesc.Unwrap());
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();
    auto buffer =
        device_->CreatePlacedBuffer({.backingBlock = backing.Unwrap(),
                                     .offset = offset,
                                     .requiredAllocationSize = req.requiredAllocationSize,
                                     .requiredAllocationAlignment = req.requiredAllocationAlignment,
                                     .memoryTypeBits = req.memoryCompatibilityMask,
                                     .buffer = bufferDesc});
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    buffers_.push_back(buffer.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const ResourceBarrierDesc barrier{
        .kind = ResourceBarrierKind::Aliasing,
        .aliasing = {.backingBlock = backing.Unwrap(),
                     .offset = offset,
                     .size = req.requiredAllocationSize,
                     .after = {.kind = AliasedResourceKind::Buffer, .buffer = buffer.Unwrap()}}};
    EXPECT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    device_->WaitIdle();
    // Releasing the backing is only a request while it still has a placed resource.
    device_->ReleaseBackingBlock(backing.Unwrap());
    EXPECT_FALSE(device_->IsBackingBlockReleased(backing.Unwrap()));
    device_->DestroyBuffer(buffer.Unwrap());
    buffers_.pop_back();
    EXPECT_TRUE(device_->IsBackingBlockReleased(backing.Unwrap()));
}
#endif

#if defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiResourceContract, RejectedDescriptorBatchDoesNotPublishEarlierWrites) {
    const auto uniform =
        Buffer({.size = 256, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
    const BindGroupLayoutEntry entry{
        .binding = 0, .type = BindingType::UniformBuffer, .stages = ShaderStageMask::Vertex};
    auto layout = device_->CreateBindGroupLayout({.bindings = std::span{&entry, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    auto group = device_->AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
    const auto layoutHandle = layout.Unwrap();
    auto pipeline =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&layoutHandle, 1}});
    ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
    const std::array writes{BindGroupWrite{.bindGroup = group.Unwrap(),
                                           .binding = 0,
                                           .buffer = {.buffer = uniform, .range = 256}},
                            BindGroupWrite{.bindGroup = group.Unwrap(),
                                           .binding = 1,
                                           .buffer = {.buffer = uniform, .range = 256}}};
    ExpectInvalid(device_->UpdateBindGroup(writes));
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    // If the rejected batch published its first write, this unwritten group would bind.
    ExpectInvalid(commands->SetBindGroup(0, pipeline.Unwrap(), group.Unwrap()));
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    device_->WaitIdle();
    device_->FreeBindGroup(group.Unwrap());
    device_->DestroyPipelineLayout(pipeline.Unwrap());
    device_->DestroyBindGroupLayout(layout.Unwrap());
}
#endif

TEST_F(RhiResourceContract, BufferRegionCopiesKeepDisjointSelfCopiesAndRejectInvalidRanges) {
    const BufferInfo info{.size = 64,
                          .usage = BufferUsage::TransferSrc | BufferUsage::TransferDst,
                          .memoryUsage = MemoryUsage::GpuOnly};
    std::array<std::byte, 64> initial;
    for (std::size_t i = 0; i < initial.size(); ++i)
        initial[i] = std::byte(i);
    const auto upload = Buffer({.size = initial.size(),
                                .usage = BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::CpuToGpu});
    const auto readback = Buffer({.size = initial.size(),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, initial).IsOk());
    for (const auto entry : {ResourceState::CopySrc, ResourceState::CopyDst}) {
        const auto buffer =
            Buffer({.size = info.size, .usage = info.usage, .memoryUsage = info.memoryUsage});
        ASSERT_TRUE(device_->CopyBuffer(upload, buffer, 0, 0, initial.size()).IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        auto frame = device_->GetFrameResourceContext();
        ASSERT_TRUE(frame.IsOk());
        ResourceBarrierDesc barrier{.kind = ResourceBarrierKind::Buffer,
                                    .buffer = buffer,
                                    .before = ResourceState::Common,
                                    .after = entry};
        ASSERT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
        struct Range {
            std::uint64_t source, destination, size;
        };
        for (const auto invalid : {Range{0, 32, 0}, Range{0, 8, 16}, Range{1, 32, 16},
                                   Range{0, 32, 15}, Range{60, 0, 8}, Range{0, 60, 8}}) {
            ExpectInvalid(ValidateBufferRegionCopy(buffer, info, invalid.source, buffer, info,
                                                   invalid.destination, invalid.size));
            ExpectInvalid(commands->CopyBufferRegion(buffer, invalid.source, buffer,
                                                     invalid.destination, invalid.size));
        }
        ASSERT_TRUE(ValidateBufferRegionCopy(buffer, info, 0, buffer, info, 32, 16).IsOk());
        auto copied = commands->CopyBufferRegion(buffer, 0, buffer, 32, 16);
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
        // The second read consumes the first write, not the initial contents at offset 32.
        ASSERT_TRUE(commands->CopyBufferRegion(buffer, 32, buffer, 16, 16).IsOk());
        barrier.before = entry;
        barrier.after = ResourceState::CopySrc;
        ASSERT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
        const BufferInfo readbackInfo{.size = initial.size(),
                                      .usage = BufferUsage::TransferDst,
                                      .memoryUsage = MemoryUsage::GpuToCpu};
        ASSERT_TRUE(
            ValidateBufferRegionCopy(buffer, info, 0, readback, readbackInfo, 0, 64).IsOk());
        ASSERT_TRUE(commands->CopyBufferRegion(buffer, 0, readback, 0, 64).IsOk());
        auto target = device_->GetPresentationTargetInfo(target_);
        ASSERT_TRUE(target.IsOk());
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = target.Unwrap().colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = target.Unwrap().width;
        rendering.renderHeight = target.Unwrap().height;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        ASSERT_TRUE(commands->End().IsOk());
#if defined(DUCT_RESOURCE_TEST_D3D12)
        const auto pending = device_->CaptureResourceLeakReport();
        EXPECT_EQ(std::ranges::count_if(pending.committedResources,
                                        [](const auto& resource) {
                                            return resource.debugName ==
                                                   "buffer_region_copy_scratch";
                                        }),
                  2);
#endif
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
        batch_.reset();
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
        ASSERT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        auto completed =
            device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "self_copy_readback");
        ASSERT_TRUE(completed.IsOk());
        std::array<std::byte, 64> actual;
        ASSERT_TRUE(device_->ReadCompletedBuffer(readback, 0, actual, completed.Unwrap()).IsOk());
        auto expected = initial;
        std::copy_n(initial.begin(), 16, expected.begin() + 32);
        std::copy_n(initial.begin(), 16, expected.begin() + 16);
        EXPECT_EQ(actual, expected);
        const auto resources = device_->CaptureResourceLeakReport();
        EXPECT_FALSE(std::ranges::any_of(resources.committedResources, [](const auto& resource) {
            return resource.debugName == "buffer_region_copy_scratch";
        }));
    }
    const auto buffer = Buffer({.size = info.size, .usage = info.usage});
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const ResourceBarrierDesc barrier{.kind = ResourceBarrierKind::Buffer,
                                      .buffer = buffer,
                                      .before = ResourceState::Common,
                                      .after = ResourceState::CopyDst};
    ASSERT_TRUE(commands->TransitionResources(std::span{&barrier, 1}).IsOk());
    ASSERT_TRUE(commands->CopyBufferRegion(buffer, 0, buffer, 32, 16).IsOk());
#if defined(DUCT_RESOURCE_TEST_D3D12)
    const auto pending = device_->CaptureResourceLeakReport();
    EXPECT_TRUE(std::ranges::any_of(pending.committedResources, [](const auto& resource) {
        return resource.debugName == "buffer_region_copy_scratch";
    }));
#endif
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    const auto resources = device_->CaptureResourceLeakReport();
    EXPECT_FALSE(std::ranges::any_of(resources.committedResources, [](const auto& resource) {
        return resource.debugName == "buffer_region_copy_scratch";
    }));
}

TEST_F(RhiResourceContract, NativeDepthCopiesPreserveRawRowsAndAttachmentState) {
    constexpr std::uint32_t width = 65, height = 7;
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    auto stage =
        library.Unwrap().FindVariantStage({.shader = duct::shader::Id{"postprocess.tonemap"},
                                           .variant = "default",
                                           .entryPoint = duct::shader::EntryPointId{"main"}},
                                          duct::shader::Stage::Vertex, kBackend);
    ASSERT_TRUE(stage.IsOk()) << FormatError(stage.GetError());
    const auto& vs = stage.Unwrap();
    auto module = device_->CreateShaderModule({.format = vs.bytecode.format,
                                               .stage = ShaderStage::Vertex,
                                               .bytecode = vs.bytecode.bytes,
                                               .entryPoint = "main"});
    ASSERT_TRUE(module.IsOk()) << FormatError(module.GetError());
    shaders_.push_back(module.Unwrap());
    auto layout = device_->CreatePipelineLayout({});
    ASSERT_TRUE(layout.IsOk());
    layouts_.push_back(layout.Unwrap());
    for (const auto format : {Format::D16_UNorm, Format::D32_SFloat}) {
        const auto bpp = FormatBlockLayout(format).bytesPerBlock;
        const auto align = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
        // Exercise padding on Vulkan too, even when its legal pitch is smaller.
        const auto alignment = (std::max)(std::uint64_t{256}, align);
        const auto pitch =
            static_cast<std::uint32_t>((width * bpp + alignment - 1) / alignment * alignment);
        const auto size = pitch * height;
        const auto frame = Buffer({.size = size,
                                   .usage = BufferUsage::TransferDst,
                                   .memoryUsage = MemoryUsage::GpuToCpu});
        const auto offline = Buffer({.size = 512 + size,
                                     .usage = BufferUsage::TransferDst,
                                     .memoryUsage = MemoryUsage::GpuToCpu});
        const auto src = device_->CreateTexture(
            {.width = width,
             .height = height,
             .format = format,
             .usage = TextureUsage::DepthStencilAttachment | TextureUsage::TransferSrc,
             .optimizedClearValue = TextureOptimizedClearValue{.depth = .375F}});
        const auto dst = device_->CreateTexture(
            {.width = width,
             .height = height,
             .format = format,
             .usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled |
                      TextureUsage::TransferDst | TextureUsage::TransferSrc,
             .optimizedClearValue = TextureOptimizedClearValue{.depth = .375F}});
        ASSERT_TRUE(src.IsOk() && dst.IsOk());
        textures_.push_back(src.Unwrap());
        textures_.push_back(dst.Unwrap());
        const auto mismatch = device_->CreateTexture(
            {.width = width,
             .height = height,
             .format = format == Format::D16_UNorm ? Format::D32_SFloat : Format::D16_UNorm,
             .usage = TextureUsage::DepthStencilAttachment | TextureUsage::TransferDst});
        ASSERT_TRUE(mismatch.IsOk());
        textures_.push_back(mismatch.Unwrap());
        auto pipeline =
            device_->CreateGraphicsPipeline({.vertexShader = module.Unwrap(),
                                             .pipelineLayout = layout.Unwrap(),
                                             .depthStencil = {.depthTestEnable = true,
                                                              .depthWriteEnable = true,
                                                              .depthCompareOp = CompareOp::Always,
                                                              .depthAttachmentFormat = format}});
        ASSERT_TRUE(pipeline.IsOk()) << FormatError(pipeline.GetError());
        pipelines_.push_back(pipeline.Unwrap());
        const RenderingAttachmentTarget source{.kind = RenderingAttachmentTargetKind::Texture,
                                               .texture = src.Unwrap()};
        const RenderingAttachmentTarget target{.kind = RenderingAttachmentTargetKind::Texture,
                                               .texture = dst.Unwrap()};
        BufferTextureCopyRegion region{
            .bufferOffset = 512, .bufferRowLength = pitch / bpp, .width = width, .height = height};
        for (bool rewrite : {false, true}) {
            auto* cmd = BeginCommands();
            ASSERT_NE(cmd, nullptr);
            RenderingInfo info{.hasColor = false,
                               .hasDepth = true,
                               .depthAttachment = {.target = rewrite ? target : source,
                                                   .format = format,
                                                   .clearDepth = 0.375F,
                                                   .loadOp = LoadOp::Clear,
                                                   .storeOp = StoreOp::Store,
                                                   .finalState = ResourceState::DepthWrite},
                               .renderWidth = width,
                               .renderHeight = height};
            ASSERT_TRUE(cmd->BeginRendering(info).IsOk());
            ASSERT_TRUE(cmd->SetPipeline(pipeline.Unwrap()).IsOk());
            ASSERT_TRUE(
                cmd->SetViewport(
                       {.width = width, .height = height, .minDepth = .75F, .maxDepth = 1.0F})
                    .IsOk());
            ASSERT_TRUE(
                cmd->SetScissor(
                       {.x = rewrite ? 47 : 0, .y = rewrite ? 4 : 0, .width = 18, .height = 3})
                    .IsOk());
            ASSERT_TRUE(cmd->Draw(3).IsOk());
            ASSERT_TRUE(cmd->EndRendering().IsOk());
            EXPECT_TRUE(cmd->CopyTextureToBuffer(info.depthAttachment.target.texture, frame, pitch)
                            .IsErr());
            // Both images have defined depth after the first pass/copy. Keep the second pass
            // in DepthWrite for the blocking helper's snapshot/restore path.
            if (!rewrite) {
                constexpr auto initial =
                    kBackend == Backend::D3D12 ? ResourceState::Common : ResourceState::Undefined;
                const std::array barriers{ResourceBarrierDesc{.texture = source,
                                                              .before = ResourceState::DepthWrite,
                                                              .after = ResourceState::CopySrc},
                                          ResourceBarrierDesc{.texture = target,
                                                              .before = initial,
                                                              .after = ResourceState::CopyDst}};
                const auto transitioned = cmd->TransitionResources(barriers);
                ASSERT_TRUE(transitioned.IsOk()) << FormatError(transitioned.GetError());
                ResourceBarrierDesc mismatchWrite{
                    .texture = {.kind = RenderingAttachmentTargetKind::Texture,
                                .texture = mismatch.Unwrap()},
                    .before = initial,
                    .after = ResourceState::CopyDst};
                ASSERT_TRUE(cmd->TransitionResources(std::span{&mismatchWrite, 1}).IsOk());
                EXPECT_TRUE(cmd->CopyTextureRegion(source, mismatch.Unwrap(),
                                                   {.width = width, .height = height})
                                .IsErr());

                EXPECT_TRUE(cmd->CopyTextureRegion(source, dst.Unwrap(),
                                                   {.width = width - 1, .height = height})
                                .IsErr());
                EXPECT_TRUE(cmd->CopyTextureRegion(
                                   source, dst.Unwrap(),
                                   {.destinationOffsetX = 1, .width = width, .height = height})
                                .IsErr());
                ASSERT_TRUE(
                    cmd->CopyTextureRegion(source, dst.Unwrap(), {.width = width, .height = height})
                        .IsOk());
                ResourceBarrierDesc read{.texture = target,
                                         .before = ResourceState::CopyDst,
                                         .after = ResourceState::CopySrc};
                ASSERT_TRUE(cmd->TransitionResources(std::span{&read, 1}).IsOk());
                EXPECT_TRUE(cmd->CopyTextureToBuffer(dst.Unwrap(), frame, pitch - 1).IsErr());
                ASSERT_TRUE(cmd->CopyTextureToBuffer(dst.Unwrap(), frame, pitch).IsOk());
                ResourceBarrierDesc restore{.texture = target,
                                            .before = ResourceState::CopySrc,
                                            .after = ResourceState::DepthRead};
                ASSERT_TRUE(cmd->TransitionResources(std::span{&restore, 1}).IsOk());
            }
            ASSERT_TRUE(SubmitAndWait(*cmd));
            auto partial = region;
            --partial.width;
            EXPECT_TRUE(device_->CopyTextureToBuffer(dst.Unwrap(), offline, partial).IsErr());
            auto pastEnd = region;
            pastEnd.bufferOffset += 512;
            EXPECT_TRUE(device_->CopyTextureToBuffer(dst.Unwrap(), offline, pastEnd).IsErr());
            auto blocked = device_->CopyTextureToBuffer(dst.Unwrap(), offline, region);
            ASSERT_TRUE(blocked.IsOk()) << FormatError(blocked.GetError());
            const auto verify = [&](BufferHandle buffer, std::uint64_t offset) {
                std::vector<std::byte> raw(size);
                ASSERT_TRUE(device_->ReadBuffer(buffer, offset, raw).IsOk());
                for (std::uint32_t y = 0; y < height; ++y)
                    for (std::uint32_t x = 0; x < width; ++x) {
                        const auto expected =
                            (rewrite ? x >= 47 && y >= 4 : x < 18 && y < 3) ? .75F : .375F;
                        const auto* pixel = raw.data() + y * pitch + x * bpp;
                        if (format == Format::D16_UNorm) {
                            std::uint16_t value;
                            std::memcpy(&value, pixel, sizeof(value));
                            ASSERT_EQ(value,
                                      static_cast<std::uint16_t>(std::lround(expected * 65535)))
                                << x << "," << y;
                        } else {
                            float value;
                            std::memcpy(&value, pixel, sizeof(value));
                            ASSERT_EQ(value, expected) << x << "," << y;
                        }
                    }
            };
            verify(offline, 512);
            if (!rewrite)
                verify(frame, 0);
        }
    }
}

TEST_F(RhiResourceContract, AliasedAttachmentClearOverridesThePriorOccupant) {
    constexpr std::uint32_t size = 32;
    constexpr std::array colors{ClearColor{1, 0, 0, 1}, ClearColor{0, 1, 0, 1}};
    const TextureDesc desc{.width = size,
                           .height = size,
                           .format = Format::R8G8B8A8_UNorm,
                           .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                           .optimizedClearValue = TextureOptimizedClearValue{.color = colors[0]}};
    auto queried = device_->GetPlacedTextureRequirements(desc, GpuMemoryDomain::TransientFrame);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    const auto req = queried.Unwrap();
    ASSERT_FALSE(req.requiresDedicatedAllocation);
    const auto offset = req.requiredAllocationAlignment;
    auto blockDesc = MakeBackingBlockDesc(req, offset + req.requiredAllocationSize, "color alias");
    ASSERT_TRUE(blockDesc.IsOk()) << blockDesc.GetError().Message();
    auto block = device_->AllocateBackingBlock(blockDesc.Unwrap());
    ASSERT_TRUE(block.IsOk()) << block.GetError().Message();
    std::array<TextureHandle, 2> images;
    for (std::size_t i = 0; i < images.size(); ++i) {
        auto attachment = desc;
        attachment.optimizedClearValue->color = colors[i];
        auto placed = device_->CreatePlacedTexture(
            {.backingBlock = block.Unwrap(),
             .offset = offset,
             .requiredAllocationSize = req.requiredAllocationSize,
             .requiredAllocationAlignment = req.requiredAllocationAlignment,
             .memoryTypeBits = req.memoryCompatibilityMask,
             .texture = attachment,
             .initialization = PlacedResourceInitialization::Clear,
             .physicalAliasingEnabled = true});
        if (placed.IsErr())
            device_->ReleaseBackingBlock(block.Unwrap());
        ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
        images[i] = placed.Unwrap();
        textures_.push_back(images[i]);
    }
    device_->ReleaseBackingBlock(block.Unwrap());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    RenderingInfo rendering{.renderWidth = size, .renderHeight = size};
    rendering.colorAttachment = {
        .target = {.kind = RenderingAttachmentTargetKind::Texture, .texture = images[0]},
        .format = desc.format,
        .clearColor = colors[0],
        .loadOp = LoadOp::Clear,
        .storeOp = StoreOp::Store,
        .finalState = ResourceState::ColorAttachment};
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    const ResourceBarrierDesc handoff{
        .kind = ResourceBarrierKind::Aliasing,
        .aliasing = {.backingBlock = block.Unwrap(),
                     .offset = offset,
                     .size = req.requiredAllocationSize,
                     .before = {.kind = AliasedResourceKind::Texture, .texture = images[0]},
                     .after = {.kind = AliasedResourceKind::Texture, .texture = images[1]}}};
    ASSERT_TRUE(commands->TransitionResources(std::span{&handoff, 1}).IsOk());
    rendering.colorAttachment.target.texture = images[1];
    rendering.colorAttachment.clearColor = colors[1];
    rendering.colorAttachment.finalState = ResourceState::CopySrc;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(SubmitAndWait(*commands));

    const auto pitch = (std::max)(std::uint64_t{size * 4},
                                  device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto readback = Buffer({.size = pitch * size,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(device_
                    ->CopyTextureToBuffer(images[1], readback,
                                          {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4),
                                           .width = size,
                                           .height = size})
                    .IsOk());
    auto completed = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "alias color");
    ASSERT_TRUE(completed.IsOk());
    std::vector<std::byte> bytes(pitch * size);
    ASSERT_TRUE(device_->ReadCompletedBuffer(readback, 0, bytes, completed.Unwrap()).IsOk());
    constexpr std::array green{std::byte{0}, std::byte{255}, std::byte{0}, std::byte{255}};
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x)
            ASSERT_TRUE(std::ranges::equal(green, std::span(bytes).subspan(y * pitch + x * 4, 4)));
}

#if !defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiResourceContract, VulkanPackedLinearAndOptimalNeighborsUseSeparatePages) {
    namespace fg = duct::frame_graph;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    constexpr std::uint64_t bytes = 257;
    const auto buffer =
        builder.CreateBuffer({.sizeBytes = bytes, .usage = BufferUsage::Storage}).Unwrap();
    const auto texture = builder
                             .CreateTexture({.width = 32,
                                             .height = 32,
                                             .usage = TextureUsage::ColorAttachment,
                                             .format = Format::R8G8B8A8_UNorm})
                             .Unwrap();
    const auto noop = [](fg::ExecuteContext&) { return duct::Result<void>::Ok(); };
    ASSERT_TRUE(
        builder.BeginPass("buffer", fg::PassType::Compute, noop, {.hasSideEffects = true}).IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                           fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(builder.BeginPass("texture", fg::PassType::Graphics, noop, {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder.SetColorAttachment(texture, LoadOp::Clear, StoreOp::Store).IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = fg::BuildPhysicalizationPlan(graph.GetCompilePlan().Unwrap().get(), *device_, {});
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().blocks.size(), 1U);
    ASSERT_EQ(plan.Unwrap().placements.size(), 2U);
    const auto& block = plan.Unwrap().blocks[0];
    const auto& first = plan.Unwrap().placements[0];
    const auto& second = plan.Unwrap().placements[1];
    const auto granularity = block.requirements.linearOptimalGranularity;
    ASSERT_GT(granularity, 0U);
    EXPECT_EQ(block.requirements.allowedKinds,
              PlacedResourceKind::Buffer | PlacedResourceKind::Texture);
    EXPECT_EQ(block.requirements.backingBlockAlignment % granularity, 0U);
    EXPECT_LT((first.offset + first.requiredSize - 1) / granularity, second.offset / granularity);
    EXPECT_TRUE(plan.Unwrap().handoffs.empty());
}

TEST_F(RhiResourceContract, VulkanPackedRequirementsRejectEmptyIntersectionAndBindDedicatedImage) {
    const TextureDesc texture{.width = 32,
                              .height = 32,
                              .format = Format::R8G8B8A8_UNorm,
                              .usage = TextureUsage::ColorAttachment | TextureUsage::Sampled};
    auto queried = device_->GetPlacedTextureRequirements(texture, GpuMemoryDomain::TransientFrame);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    const auto req = queried.Unwrap();
    std::array<PlacedResourceRequirements, 3> members{req, req, req};
    members[0].memoryCompatibilityMask = 0b011;
    members[1].memoryCompatibilityMask = 0b110;
    members[2].memoryCompatibilityMask = 0b101;
    auto merged = device_->MergePlacedRequirements(members);
    ASSERT_TRUE(merged.IsOk()) << merged.GetError().Message();
    EXPECT_FALSE(merged.Unwrap().compatible);
    members[1].memoryCompatibilityMask = 0;
    auto malformed = device_->MergePlacedRequirements(members);
    ASSERT_TRUE(malformed.IsErr());
    EXPECT_EQ(malformed.GetError().Code(), ErrorCode::InvalidData);

    auto dedicated = req;
    dedicated.requiresDedicatedAllocation = true;
    const std::array mustSplit{dedicated, req};
    auto split = device_->MergePlacedRequirements(mustSplit);
    ASSERT_TRUE(split.IsOk());
    EXPECT_FALSE(split.Unwrap().compatible);
    auto alone = device_->MergePlacedRequirements(std::span{&dedicated, 1U});
    ASSERT_TRUE(alone.IsOk());
    EXPECT_TRUE(alone.Unwrap().requiresDedicatedAllocation);

    const auto blocks = device_->CaptureResourceLeakReport().backingResources.size();
    auto image = device_->CreatePlacedTexture(
        {.requiredAllocationSize = req.requiredAllocationSize,
         .requiredAllocationAlignment = req.requiredAllocationAlignment,
         .memoryTypeBits = req.memoryCompatibilityMask,
         .texture = texture,
         .requiresDedicatedAllocation = true});
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    textures_.push_back(image.Unwrap());
    EXPECT_EQ(device_->CaptureResourceLeakReport().backingResources.size(), blocks);
    EXPECT_TRUE(device_->GetTextureInfo(image.Unwrap()).IsOk());
}
#endif

TEST_F(RhiResourceContract, NativeComputeTimestampsRetireOnTheirOwnQueue) {
    using namespace duct;
    constexpr auto queue = GpuQueueClass::Compute;
    ASSERT_EQ(device_->GetQueueTopology().Resolve(queue), queue);
    const auto caps = device_->GetTimestampCapabilities(queue);
    ASSERT_TRUE(caps.supported && caps.calibrationAvailable);
    auto calibration = device_->ReadTimestampClock(queue);
    ASSERT_TRUE(calibration.IsOk()) << FormatError(calibration.GetError());
    const auto filename =
        kBackend == Backend::D3D12 ? "empty_compute.comp.dxil" : "empty_compute.comp.spv";
    std::ifstream input(std::filesystem::path(DUCT_RHI_SHADER_DIR) / filename,
                        std::ios::binary | std::ios::ate);
    ASSERT_TRUE(input.is_open());
    const auto size = input.tellg();
    ASSERT_GT(size, 0);
    std::vector<std::byte> bytecode(static_cast<std::size_t>(size));
    input.seekg(0);
    ASSERT_TRUE(input.read(reinterpret_cast<char*>(bytecode.data()), size));
    auto shader = device_->CreateShaderModule({.format = kBackend == Backend::D3D12
                                                             ? ShaderBytecodeFormat::Dxil
                                                             : ShaderBytecodeFormat::Spirv,
                                               .stage = ShaderStage::Compute,
                                               .bytecode = bytecode,
                                               .entryPoint = "main"});
    ASSERT_TRUE(shader.IsOk()) << FormatError(shader.GetError());
    shaders_.push_back(shader.Unwrap());
    auto layout = device_->CreatePipelineLayout({});
    ASSERT_TRUE(layout.IsOk()) << FormatError(layout.GetError());
    layouts_.push_back(layout.Unwrap());
    auto pipeline = device_->CreateComputePipeline(
        {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
    ASSERT_TRUE(pipeline.IsOk()) << FormatError(pipeline.GetError());
    computePipelines_.push_back(pipeline.Unwrap());
    auto pool = device_->CreateTimestampQueryPool(
        {.count = 2, .debugName = "Independent Compute timestamps", .queue = queue});
    ASSERT_TRUE(pool.IsOk()) << FormatError(pool.GetError());
    struct PoolLease {
        rhi::Device& device;
        TimestampQueryPoolHandle pool;
        ~PoolLease() {
            device.WaitIdle();
            device.DestroyTimestampQueryPool(pool);
        }
    } lease{*device_, pool.Unwrap()};
    auto acquired = device_->AcquireQueueCommandList(queue);
    ASSERT_TRUE(acquired.IsOk()) << FormatError(acquired.GetError());
    auto replacement = device_->AcquireQueueCommandList(queue);
    ASSERT_TRUE(replacement.IsOk()) << FormatError(replacement.GetError());
    auto copy = device_->AcquireQueueCommandList(GpuQueueClass::Copy);
    ASSERT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
    auto* commands = acquired.Unwrap();
    auto* next = replacement.Unwrap();
    ASSERT_TRUE(copy.Unwrap()->Begin().IsOk());
    const auto wrongQueue = copy.Unwrap()->ResetTimestamps(lease.pool, 0, 2);
    ASSERT_TRUE(wrongQueue.IsErr());
    EXPECT_EQ(wrongQueue.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(device_->DiscardQueueCommandList(*copy.Unwrap()).IsOk());
    ASSERT_TRUE(commands->Begin().IsOk());
    ASSERT_TRUE(commands->ResetTimestamps(lease.pool, 0, 2).IsOk());
    ASSERT_TRUE(commands->WriteTimestamp(lease.pool, 0).IsOk());
    ASSERT_TRUE(commands->SetComputePipeline(pipeline.Unwrap()).IsOk());
    for (int n = 0; n < 32; ++n)
        ASSERT_TRUE(commands->Dispatch(16, 16, 1).IsOk());
    ASSERT_TRUE(commands->WriteTimestamp(lease.pool, 1).IsOk());
    ASSERT_TRUE(commands->ResolveTimestamps(lease.pool, 0, 2).IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    const std::array<rhi::CommandList*, 1> batch{commands};
    auto submitted = device_->SubmitQueueBatch(queue, batch, {});
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    ASSERT_TRUE(std::holds_alternative<QueuePoint>(submitted.Unwrap()));
    const auto point = std::get<QueuePoint>(submitted.Unwrap());
    ASSERT_EQ(point.queue, queue);
    ASSERT_TRUE(next->Begin().IsOk());
    ASSERT_FALSE(Completed(device_->GetCompletedFrontier(), FrontierAt(point)));
    const auto busy = next->ResetTimestamps(lease.pool, 0, 2);
    ASSERT_TRUE(busy.IsErr());
    EXPECT_EQ(busy.GetError().Code(), ErrorCode::InvalidState);
    std::array<std::uint64_t, 2> ticks{};
    auto early = device_->ReadTimestamps(lease.pool, 0, 2, ticks);
    ASSERT_TRUE(early.IsOk()) << FormatError(early.GetError());
    EXPECT_FALSE(early.Unwrap());
    device_->WaitIdle();
    const auto completed = device_->PollCompletedFrontier();
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_TRUE(Completed(completed.Unwrap(), FrontierAt(point)));
    auto ready = device_->ReadTimestamps(lease.pool, 0, 2, ticks);
    ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
    ASSERT_TRUE(ready.Unwrap());
    const auto ns = TimestampDeltaNs(ticks[0], ticks[1], caps.validBits, caps.periodNs);
    EXPECT_GT(ns, 0.0);
    EXPECT_TRUE(next->ResetTimestamps(lease.pool, 0, 2).IsOk());
    EXPECT_TRUE(device_->DiscardQueueCommandList(*next).IsOk());
    std::printf(
        "Compute timestamps: frequency=%.3f Hz validBits=%u deviation=%llu ns duration=%.1f ns\n",
        1.0e9 / caps.periodNs, caps.validBits,
        static_cast<unsigned long long>(calibration.Unwrap().deviationNs), ns);
}

TEST_F(RhiResourceContract, EmptyComputeLayoutDispatchesBeforeAndAfterAnotherRootSignature) {
    const auto filename =
        kBackend == Backend::D3D12 ? "empty_compute.comp.dxil" : "empty_compute.comp.spv";
    std::ifstream input(std::filesystem::path(DUCT_RHI_SHADER_DIR) / filename,
                        std::ios::binary | std::ios::ate);
    ASSERT_TRUE(input.is_open());
    const auto size = input.tellg();
    ASSERT_GT(size, 0);
    std::vector<std::byte> bytecode(static_cast<std::size_t>(size));
    input.seekg(0);
    ASSERT_TRUE(input.read(reinterpret_cast<char*>(bytecode.data()), size));
    auto shader = device_->CreateShaderModule({.format = kBackend == Backend::D3D12
                                                             ? ShaderBytecodeFormat::Dxil
                                                             : ShaderBytecodeFormat::Spirv,
                                               .stage = ShaderStage::Compute,
                                               .bytecode = bytecode,
                                               .entryPoint = "main"});
    ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
    shaders_.push_back(shader.Unwrap());
    for (bool hasParameters : {false, true}) {
        const PushConstantRange push{.stages = ShaderStageMask::Compute, .size = 16};
        auto layout = device_->CreatePipelineLayout(
            {.pushConstantRanges =
                 hasParameters ? std::span{&push, 1} : std::span<const PushConstantRange>{}});
        ASSERT_TRUE(layout.IsOk());
        layouts_.push_back(layout.Unwrap());
        auto pipeline = device_->CreateComputePipeline(
            {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        computePipelines_.push_back(pipeline.Unwrap());
    }
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    ASSERT_TRUE(commands->SetComputePipeline(computePipelines_[0]).IsOk());
    ASSERT_TRUE(commands->Dispatch(1, 1, 1).IsOk()); // No bind group or push call.
    ASSERT_TRUE(commands->SetComputePipeline(computePipelines_[1]).IsOk());
    const std::array<std::uint32_t, 4> values{};
    ASSERT_TRUE(commands
                    ->PushConstants(layouts_[1], ShaderStageMask::Compute, 0,
                                    std::as_bytes(std::span{values}))
                    .IsOk());
    ASSERT_TRUE(commands->Dispatch(1, 1, 1).IsOk());
    ASSERT_TRUE(commands->SetComputePipeline(computePipelines_[0]).IsOk());
    ASSERT_TRUE(commands->Dispatch(1, 1, 1).IsOk()); // Must replace the other root signature.
    auto target = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(target.IsOk());
    RenderingInfo rendering;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                        .presentationTarget = target_};
    rendering.colorAttachment.format = target.Unwrap().colorFormat;
    rendering.colorAttachment.finalState = ResourceState::Present;
    rendering.renderWidth = target.Unwrap().width;
    rendering.renderHeight = target.Unwrap().height;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<SubmittedPresentationBatch>(submitted.Unwrap()));
}

#if !defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiResourceContract, BcUploadRejectsUnalignedImageHeightBeforeNativeRecording) {
    auto texture =
        device_->CreateTexture({.width = 8,
                                .height = 8,
                                .format = Format::BC7_UNorm,
                                .usage = TextureUsage::TransferDst | TextureUsage::TransferSrc});
    ASSERT_TRUE(texture.IsOk());
    textures_.push_back(texture.Unwrap());
    std::array<std::byte, 64> expected;
    for (std::size_t i = 0; i < expected.size(); ++i)
        expected[i] = std::byte(i);
    const auto upload = Buffer(
        {.size = 128, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    const auto readback = Buffer({.size = expected.size(),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, expected).IsOk());
    for (const std::uint32_t imageHeight : {0, 8, 9, 12}) {
        SCOPED_TRACE(imageHeight);
        BufferTextureCopyRegion region{.bufferImageHeight = imageHeight, .width = 8, .height = 8};
        auto uploaded = device_->CopyBufferToTexture(upload, texture.Unwrap(), region);
        if (imageHeight == 9) {
            ExpectInvalid(uploaded);
            continue;
        }
        ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
        ASSERT_TRUE(
            device_->CopyTextureToBuffer(texture.Unwrap(), readback, {.width = 8, .height = 8})
                .IsOk());
        std::array<std::byte, 64> actual;
        ASSERT_TRUE(device_->ReadBuffer(readback, 0, actual).IsOk());
        EXPECT_EQ(actual, expected);
    }
}
#else
TEST_F(RhiResourceContract, BcTailUploadPreservesLogicalImageHeight) {
    auto texture =
        device_->CreateTexture({.width = 8,
                                .height = 8,
                                .mipLevels = 4,
                                .format = Format::BC7_UNorm,
                                .usage = TextureUsage::TransferDst | TextureUsage::TransferSrc});
    ASSERT_TRUE(texture.IsOk());
    textures_.push_back(texture.Unwrap());
    const auto pitch = std::max<std::uint64_t>(
        16, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto upload = Buffer(
        {.size = pitch, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    const auto readback = Buffer(
        {.size = pitch, .usage = BufferUsage::TransferDst, .memoryUsage = MemoryUsage::GpuToCpu});
    std::array<std::byte, 16> expected;
    for (std::size_t i = 0; i < expected.size(); ++i)
        expected[i] = std::byte(i);
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, expected).IsOk());
    for (const std::uint32_t imageHeight : {0, 1, 4}) {
        SCOPED_TRACE(imageHeight);
        BufferTextureCopyRegion region{.bufferRowLength =
                                           static_cast<std::uint32_t>(pitch / 16) * 4,
                                       .bufferImageHeight = imageHeight,
                                       .subresource = {.mipLevel = 3},
                                       .width = 1,
                                       .height = 1};
        auto uploaded = device_->CopyBufferToTexture(upload, texture.Unwrap(), region);
        if (imageHeight == 4) {
            ExpectInvalid(uploaded); // Existing D3D12 2D copies do not accept image-height padding.
            continue;
        }
        ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
        region.bufferImageHeight = 0;
        ASSERT_TRUE(device_->CopyTextureToBuffer(texture.Unwrap(), readback, region).IsOk());
        std::vector<std::byte> actual(pitch);
        ASSERT_TRUE(device_->ReadBuffer(readback, 0, actual).IsOk());
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), actual.begin()));
    }
}
#endif

#if defined(DUCT_RESOURCE_TEST_D3D12)
class ForwardIndexedResourceContract : public RhiResourceContract {
    void SetUp() override {
        RequireIndexedTable();
        RhiResourceContract::SetUp();
    }
};

TEST_F(ForwardIndexedResourceContract,
       ForwardShadowedReflectionsRootSignatureAdmitsOneStructuredSrv) {
    namespace shader = duct::shader;
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const shader::VariantKey forward{.shader = {"scene_renderer.forward"},
                                     .variant = "shadowed_local_reflections",
                                     .entryPoint = {"main"}};
    const shader::VariantKey fixture{
        .shader = {"rhi.structured_buffer_chain"}, .variant = "default", .entryPoint = {"main"}};
    auto vertex = library.Unwrap().FindVariantStage(forward, shader::Stage::Vertex, kBackend);
    ASSERT_TRUE(vertex.IsOk()) << vertex.GetError().Message();
    auto fragment = library.Unwrap().FindVariantStage(forward, shader::Stage::Fragment, kBackend);
    ASSERT_TRUE(fragment.IsOk()) << fragment.GetError().Message();
    auto srv = library.Unwrap().FindVariantStage(fixture, shader::Stage::Fragment, kBackend);
    ASSERT_TRUE(srv.IsOk()) << srv.GetError().Message();
    ASSERT_EQ(srv.Unwrap().reflection.resources.size(), 1U);

    auto reflection = fragment.Unwrap().reflection;
    for (const auto& resource : vertex.Unwrap().reflection.resources) {
        const auto existing =
            std::ranges::find_if(reflection.resources, [&](const auto& candidate) {
                return candidate.group == resource.group && candidate.slot == resource.slot;
            });
        if (existing == reflection.resources.end()) {
            reflection.resources.push_back(resource);
        } else {
            ASSERT_EQ(existing->type, resource.type);
            ASSERT_EQ(existing->count, resource.count);
            existing->stages = existing->stages | resource.stages;
        }
    }
    reflection.pushConstants = vertex.Unwrap().reflection.pushConstants;
    ASSERT_EQ(reflection.pushConstants.size(), 1U);
    EXPECT_EQ(reflection.pushConstants[0].size, 64U);

    auto added = srv.Unwrap().reflection.resources[0];
    added.slot = 5;
    reflection.resources.push_back(added);
    auto descriptor = shader::BuildPipelineLayoutDescriptor(reflection);
    ASSERT_EQ(descriptor.groups.size(), 4U);
    // Use the same group order as GeometryPass::EnsureShadows.
    constexpr std::array<std::string_view, 4> groupOrder{"Frame", "SceneResources", "Environment",
                                                         "Shadow"};
    std::array<BindGroupLayoutHandle, groupOrder.size()> ordered{};
    for (std::size_t index = 0; index < groupOrder.size(); ++index) {
        const auto group = std::ranges::find_if(descriptor.groups, [&](const auto& candidate) {
            return candidate.group.value == groupOrder[index];
        });
        ASSERT_NE(group, descriptor.groups.end()) << groupOrder[index];
        std::vector<BindGroupLayoutEntry> bindings;
        for (const auto& resource : group->resources) {
            bindings.push_back({.binding = resource.slot,
                                .type = resource.type,
                                .stages = resource.stages,
                                .count = resource.count,
                                .sampledView = resource.sampledView});
        }
        auto layout = device_->CreateBindGroupLayout(
            {.bindings = bindings,
             .mode =
                 index == 1 ? DescriptorLayoutMode::Indexed : DescriptorLayoutMode::Conventional});
        ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
        ordered[index] = layout.Unwrap();
        bindGroupLayouts_.push_back(layout.Unwrap());
    }
    const auto& model = descriptor.pushConstants.front();
    const PushConstantRange push{
        .stages = model.stages, .offset = model.offset, .size = model.size};
    auto root = device_->CreatePipelineLayout({.bindGroupLayouts = ordered,
                                               .pushConstantRanges = std::span{&push, 1},
                                               .debugName = "shadowed_reflections_structured_srv"});
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    layouts_.push_back(root.Unwrap());
}
#endif

TEST_F(RhiResourceContract, FrameGraphCopiesStagingAndComputeStorageFeedsFragment) {
    namespace fg = duct::frame_graph;
    namespace shader = duct::shader;
    constexpr std::array<std::uint32_t, 4> prefix{9, 31, 77, 255};
    constexpr std::array<std::uint32_t, 4> result{85, 35, 11, 255};
    constexpr auto stride = sizeof(prefix);
    constexpr std::uint64_t viewSize = 2 * stride;
    constexpr auto storageUsage = BufferUsage::Storage | BufferUsage::TransferDst;
    constexpr auto colorUsage =
        TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled;
    constexpr auto format = Format::R8G8B8A8_UNorm;
    constexpr std::uint32_t extent = 8;
    const auto& limits = device_->GetFeatureProfile().limits;
    const auto viewOffset =
        std::max<std::uint64_t>(stride, limits.dynamicStorageBufferOffsetAlignment);
    const auto pitch = std::max<std::uint64_t>(extent * 4, limits.bufferCopyRowPitchAlignment);

    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const auto find = [&](const char* package, shader::Stage stage) {
        return library.Unwrap().FindVariantStage(
            {.shader = {package}, .variant = "default", .entryPoint = {"main"}}, stage, kBackend);
    };
    auto vertex = find("postprocess.tonemap", shader::Stage::Vertex);
    ASSERT_TRUE(vertex.IsOk()) << vertex.GetError().Message();
    auto fragment = find("rhi.structured_buffer_chain", shader::Stage::Fragment);
    ASSERT_TRUE(fragment.IsOk()) << fragment.GetError().Message();
    auto compute = find("rhi.structured_buffer_chain", shader::Stage::Compute);
    ASSERT_TRUE(compute.IsOk()) << compute.GetError().Message();
    const auto load = [&](const shader::Package& package) -> duct::Result<ShaderHandle> {
        DUCT_TRY_ASSIGN(auto stage, shader::ToRhiShaderStage(package.stage));
        DUCT_TRY_ASSIGN(auto module,
                        device_->CreateShaderModule({.format = package.bytecode.format,
                                                     .stage = stage,
                                                     .bytecode = package.bytecode.bytes,
                                                     .entryPoint = "main"}));
        shaders_.push_back(module);
        return duct::Result<ShaderHandle>::Ok(module);
    };
    auto vs = load(vertex.Unwrap());
    ASSERT_TRUE(vs.IsOk()) << vs.GetError().Message();
    auto ps = load(fragment.Unwrap());
    ASSERT_TRUE(ps.IsOk()) << ps.GetError().Message();
    auto cs = load(compute.Unwrap());
    ASSERT_TRUE(cs.IsOk()) << cs.GetError().Message();

    auto gpu = duct::gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto allocated =
        gpu.Unwrap().CreateBuffer({.size = viewOffset + viewSize, .usage = storageUsage});
    ASSERT_TRUE(allocated.IsOk()) << allocated.GetError().Message();
    const auto storage = allocated.Unwrap();
    // The fixture's failure cleanup takes over if the test exits before GPU retirement.
    buffers_.push_back(storage);
    struct BoundBuffer {
        BindGroupHandle group;
        PipelineHandle layout;
    };
    const auto bind = [&](const shader::ResourceBinding& reflected) -> duct::Result<BoundBuffer> {
        const BindGroupLayoutEntry entry{
            .binding = reflected.slot, .type = reflected.type, .stages = reflected.stages};
        DUCT_TRY_ASSIGN(auto groupLayout,
                        device_->CreateBindGroupLayout({.bindings = std::span{&entry, 1}}));
        bindGroupLayouts_.push_back(groupLayout);
        DUCT_TRY_ASSIGN(auto layout, device_->CreatePipelineLayout(
                                         {.bindGroupLayouts = std::span{&groupLayout, 1}}));
        layouts_.push_back(layout);
        DUCT_TRY_ASSIGN(auto group, device_->AllocateBindGroup(groupLayout));
        bindGroups_.push_back(group);
        const BindGroupWrite write{
            .bindGroup = group,
            .binding = entry.binding,
            .type = entry.type,
            .buffer = {
                .buffer = storage, .offset = viewOffset, .range = viewSize, .stride = stride}};
        DUCT_TRY(device_->UpdateBindGroup(std::span{&write, 1}));
        return duct::Result<BoundBuffer>::Ok({group, layout});
    };
    ASSERT_EQ(fragment.Unwrap().reflection.resources.size(), 1U);
    ASSERT_EQ(compute.Unwrap().reflection.resources.size(), 1U);
    const auto& reflectedSrv = fragment.Unwrap().reflection.resources[0];
    auto pixelBuffer = bind(reflectedSrv);
    ASSERT_TRUE(pixelBuffer.IsOk()) << pixelBuffer.GetError().Message();
    auto computeBuffer = bind(compute.Unwrap().reflection.resources[0]);
    ASSERT_TRUE(computeBuffer.IsOk()) << computeBuffer.GetError().Message();

    const BindGroupLayoutEntry multipleStages{.binding = 0,
                                              .type = reflectedSrv.type,
                                              .stages = ShaderStageMask::Fragment |
                                                        ShaderStageMask::Compute};
    ExpectInvalid(device_->CreateBindGroupLayout({.bindings = std::span{&multipleStages, 1}}));
    const std::array overlap{BindGroupLayoutEntry{.binding = 0,
                                                  .type = BindingType::CombinedImageSampler,
                                                  .stages = ShaderStageMask::Fragment,
                                                  .count = 2},
                             BindGroupLayoutEntry{.binding = 1,
                                                  .type = reflectedSrv.type,
                                                  .stages = ShaderStageMask::Fragment}};
    ExpectInvalid(device_->CreateBindGroupLayout({.bindings = overlap}));

    auto graphics = device_->CreateGraphicsPipeline({.vertexShader = vs.Unwrap(),
                                                     .fragmentShader = ps.Unwrap(),
                                                     .pipelineLayout = pixelBuffer.Unwrap().layout,
                                                     .colorAttachmentFormat = format});
    ASSERT_TRUE(graphics.IsOk()) << graphics.GetError().Message();
    pipelines_.push_back(graphics.Unwrap());
    auto kernel = device_->CreateComputePipeline(
        {.computeShader = cs.Unwrap(), .pipelineLayout = computeBuffer.Unwrap().layout});
    ASSERT_TRUE(kernel.IsOk()) << kernel.GetError().Message();
    computePipelines_.push_back(kernel.Unwrap());
    auto color = device_->CreateTexture(
        {.width = extent,
         .height = extent,
         .format = format,
         .usage = colorUsage,
         .optimizedClearValue = TextureOptimizedClearValue{.color = {0, 0, 0, 1}}});
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    textures_.push_back(color.Unwrap());
    const auto readback = Buffer({.size = pitch * extent,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});

    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    auto frame = device_->GetFrameResourceContext();
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    const auto frameResource = frame.Unwrap();
    std::vector<BufferHandle> staging(frameResource.framesInFlight);
    ASSERT_LT(frameResource.frameSlot, staging.size());
    auto& upload = staging[frameResource.frameSlot];
    constexpr std::uint64_t stagingOffset = stride;
    upload = Buffer({.size = stagingOffset + stride,
                     .usage = BufferUsage::TransferSrc,
                     .memoryUsage = MemoryUsage::CpuToGpu});
    ASSERT_TRUE(upload.IsValid());
    const auto written =
        device_->WriteBuffer(upload, stagingOffset, std::as_bytes(std::span{prefix}));
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();

    RenderingInfo rendering;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                        .texture = color.Unwrap()};
    rendering.colorAttachment.format = format;
    rendering.colorAttachment.clearColor = {0, 0, 0, 1};
    rendering.colorAttachment.finalState = ResourceState::ColorAttachment;
    rendering.renderWidth = rendering.renderHeight = extent;
    auto initialized = commands->BeginRendering(rendering);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(commands->EndRendering().IsOk());
    rendering.transitionPolicy = RenderingTransitionPolicy::External;

    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto source =
        builder.ImportBuffer("staging", upload,
                             {.sizeBytes = stagingOffset + stride,
                              .usage = BufferUsage::TransferSrc,
                              .memoryUsage = MemoryUsage::CpuToGpu,
                              .initialState = ResourceState::CopySrc,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto table =
        builder.ImportBuffer("table", storage,
                             {.sizeBytes = viewOffset + viewSize,
                              .usage = storageUsage,
                              .initialState = ResourceState::Common,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto target =
        builder.ImportTexture("color", color.Unwrap(),
                              {.width = extent,
                               .height = extent,
                               .usage = colorUsage,
                               .format = format,
                               .initialState = ResourceState::ColorAttachment,
                               .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                               .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                               .outputKind = fg::FrameOutputKind::Offscreen,
                               .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    const auto destination =
        builder.ImportBuffer("readback", readback,
                             {.sizeBytes = pitch * extent,
                              .usage = BufferUsage::TransferDst,
                              .memoryUsage = MemoryUsage::GpuToCpu,
                              .initialState = ResourceState::CopyDst,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});

    const auto setupGraph = [&]() -> duct::Result<void> {
        DUCT_TRY(builder.BeginPass("upload_prefix", fg::PassType::Copy,
                                   [&](fg::ExecuteContext& context) {
                                       return context.commandList.CopyBufferRegion(
                                           upload, stagingOffset, storage, viewOffset, stride);
                                   }));
        DUCT_TRY(builder.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                              fg::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.Write(table, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.BeginPass("write_second_record", fg::PassType::Compute,
                                   [&](fg::ExecuteContext& context) -> duct::Result<void> {
                                       auto& cmd = context.commandList;
                                       DUCT_TRY(cmd.SetComputePipeline(kernel.Unwrap()));
                                       DUCT_TRY(
                                           cmd.SetComputeBindGroup(0, computeBuffer.Unwrap().layout,
                                                                   computeBuffer.Unwrap().group));
                                       return cmd.Dispatch(1, 1, 1);
                                   }));
        DUCT_TRY(builder.ReadWriteStorage(table));
        DUCT_TRY(
            builder.BeginPass("draw_structured_records", fg::PassType::Graphics,
                              [&](fg::ExecuteContext& context) -> duct::Result<void> {
                                  auto& cmd = context.commandList;
                                  DUCT_TRY(cmd.BeginRendering(rendering));
                                  DUCT_TRY(cmd.SetPipeline(graphics.Unwrap()));
                                  DUCT_TRY(cmd.SetViewport({.width = extent, .height = extent}));
                                  DUCT_TRY(cmd.SetScissor({.width = extent, .height = extent}));
                                  DUCT_TRY(cmd.SetBindGroup(0, pixelBuffer.Unwrap().layout,
                                                            pixelBuffer.Unwrap().group));
                                  DUCT_TRY(cmd.Draw(3));
                                  return cmd.EndRendering();
                              }));
        DUCT_TRY(builder.Read(table, ResourceState::ShaderRead,
                              fg::FrameAccessStage::FragmentShader,
                              fg::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.SetColorAttachment(target, LoadOp::Clear, StoreOp::Store));
        DUCT_TRY(builder.BeginPass("read_pixels", fg::PassType::Copy,
                                   [&](fg::ExecuteContext& context) {
                                       return context.commandList.CopyTextureToBuffer(
                                           color.Unwrap(), readback,
                                           static_cast<std::uint32_t>(pitch));
                                   },
                                   {.hasSideEffects = true}));
        DUCT_TRY(builder.Read(target, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                              fg::FrameQueueIntent::Graphics));
        return builder.Write(destination, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             fg::FrameQueueIntent::Graphics);
    };
    auto setup = setupGraph();
    ASSERT_TRUE(setup.IsOk()) << setup.GetError().Message();
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(plan.Unwrap().get().barriers, [table](const auto& barrier) {
        return barrier.resource == table && barrier.srcState == ResourceState::ShaderWrite &&
               barrier.dstState == ResourceState::ShaderRead &&
               barrier.dstShaderReadStages == ShaderStageMask::Fragment;
    }));
    auto executed = graph.Execute(*device_, *commands, {});
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();

    auto info = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    RenderingInfo present;
    present.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                      .presentationTarget = target_};
    present.colorAttachment.format = info.Unwrap().colorFormat;
    present.colorAttachment.finalState = ResourceState::Present;
    present.renderWidth = info.Unwrap().width;
    present.renderHeight = info.Unwrap().height;
    ASSERT_TRUE(commands->BeginRendering(present).IsOk());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto* tracked = std::get_if<SubmittedPresentationBatch>(&submitted.Unwrap());
    ASSERT_NE(tracked, nullptr);
    auto retired = gpu.Unwrap().RetireBuffer(
        storage, device_->GraphicsRetirementToken(tracked->Progress(), frameResource.frameSerial));
    ASSERT_TRUE(retired.IsOk()) << retired.GetError().Message();
    auto completed = device_->WaitForFrameCompletion(frameResource);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    gpu.Unwrap().CollectRetired();
    ASSERT_TRUE(device_->GetBufferInfo(storage).IsErr());
    std::erase(buffers_, storage);

    std::vector<std::byte> pixels(pitch * extent);
    auto read = device_->ReadBuffer(readback, 0, pixels);
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    for (std::uint32_t x = 0; x < extent; ++x) {
        const auto& expected = x < extent / 2 ? prefix : result;
        for (std::size_t c = 0; c < expected.size(); ++c) {
            EXPECT_EQ(std::to_integer<std::uint32_t>(pixels[(extent / 2) * pitch + x * 4 + c]),
                      expected[c])
                << "pixel x=" << x << ", channel=" << c;
        }
    }
}

class StorageTextureContract : public RhiResourceContract {
  protected:
    struct Program {
        PipelineHandle pipeline;
        PipelineHandle layout;
        BindGroupHandle group;
    };

    auto Module(const char* id, ShaderStage stage) -> duct::Result<ShaderHandle> {
        namespace shader = duct::shader;
        DUCT_TRY_ASSIGN(auto library,
                        shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
        const auto shaderStage = stage == ShaderStage::Compute  ? shader::Stage::Compute
                                 : stage == ShaderStage::Vertex ? shader::Stage::Vertex
                                                                : shader::Stage::Fragment;
        DUCT_TRY_ASSIGN(
            auto package,
            library.FindVariantStage({.shader = {id}, .variant = "default", .entryPoint = {"main"}},
                                     shaderStage, kBackend));
        DUCT_TRY_ASSIGN(auto module,
                        device_->CreateShaderModule({.format = package.bytecode.format,
                                                     .stage = stage,
                                                     .bytecode = package.bytecode.bytes,
                                                     .entryPoint = "main"}));
        shaders_.push_back(module);
        return duct::Result<ShaderHandle>::Ok(module);
    }

    auto CreateProgram(const char* id, std::span<const BindGroupLayoutEntry> bindings,
                       std::span<const PushConstantRange> push = {}, bool fragment = false)
        -> duct::Result<Program> {
        DUCT_TRY_ASSIGN(auto groupLayout, device_->CreateBindGroupLayout({.bindings = bindings}));
        bindGroupLayouts_.push_back(groupLayout);
        DUCT_TRY_ASSIGN(auto layout, device_->CreatePipelineLayout(
                                         {.bindGroupLayouts = std::span{&groupLayout, 1},
                                          .pushConstantRanges = push}));
        layouts_.push_back(layout);
        DUCT_TRY_ASSIGN(auto group, device_->AllocateBindGroup(groupLayout));
        bindGroups_.push_back(group);
        if (fragment) {
            DUCT_TRY_ASSIGN(auto vertex, Module("postprocess.tonemap", ShaderStage::Vertex));
            DUCT_TRY_ASSIGN(auto pixel, Module(id, ShaderStage::Fragment));
            DUCT_TRY_ASSIGN(auto pipeline, device_->CreateGraphicsPipeline(
                                               {.vertexShader = vertex,
                                                .fragmentShader = pixel,
                                                .pipelineLayout = layout,
                                                .colorAttachmentFormat = Format::R32_SFloat,
                                                .cullMode = CullMode::None}));
            pipelines_.push_back(pipeline);
            return duct::Result<Program>::Ok({pipeline, layout, group});
        }
        DUCT_TRY_ASSIGN(auto shader, Module(id, ShaderStage::Compute));
        DUCT_TRY_ASSIGN(auto pipeline, device_->CreateComputePipeline(
                                           {.computeShader = shader, .pipelineLayout = layout}));
        computePipelines_.push_back(pipeline);
        return duct::Result<Program>::Ok({pipeline, layout, group});
    }

    auto Texture(const TextureDesc& desc) -> duct::Result<TextureHandle> {
        DUCT_TRY_ASSIGN(auto texture, device_->CreateTexture(desc));
        textures_.push_back(texture);
        return duct::Result<TextureHandle>::Ok(texture);
    }

    static auto Dispatch(CommandList& cmd, Program program, std::uint32_t x, std::uint32_t y)
        -> duct::Result<void> {
        DUCT_TRY(cmd.SetComputePipeline(program.pipeline));
        DUCT_TRY(cmd.SetComputeBindGroup(0, program.layout, program.group));
        return cmd.Dispatch(x, y, 1);
    }

    auto Finish(CommandList& cmd, GpuRetirementToken* token = nullptr) -> duct::Result<void> {
        DUCT_TRY_ASSIGN(auto frame, device_->GetFrameResourceContext());
        DUCT_TRY_ASSIGN(auto targetInfo, device_->GetPresentationTargetInfo(target_));
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = targetInfo.colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = targetInfo.width;
        rendering.renderHeight = targetInfo.height;
        DUCT_TRY(cmd.BeginRendering(rendering));
        DUCT_TRY(cmd.EndRendering());
        DUCT_TRY(cmd.End());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), cmd);
        batch_.reset();
        if (submitted.IsErr())
            return duct::PropagateError(std::move(submitted).TakeError());
        const auto* tracked = std::get_if<SubmittedPresentationBatch>(&submitted.Unwrap());
        if (!tracked)
            return duct::Result<void>::Err(ErrorCode::InvalidState, "No tracked GPU submission",
                                           duct::ErrorSubsystem::Rendering);
        if (token)
            *token = device_->GraphicsRetirementToken(tracked->Progress(), frame.frameSerial);
        return device_->WaitForFrameCompletion(frame);
    }

    static auto InitializeTexture(CommandList& cmd, TextureHandle texture) -> duct::Result<void> {
        const ResourceBarrierDesc barrier{
            .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = texture},
            .before =
                kBackend == Backend::Vulkan ? ResourceState::Undefined : ResourceState::Common,
            .after = ResourceState::Common,
        };
        return cmd.TransitionResources(std::span{&barrier, 1});
    }
};

TEST_F(StorageTextureContract, OceanCapillaryAssemblePreservesSignedSlopeAndSecondMoments) {
    // All three formats have tightly packed rows aligned to D3D12's 256-byte copy pitch.
    constexpr std::uint32_t side = 64;
    constexpr float sx = 0.30F;
    constexpr float sz = -0.15F;
    constexpr auto cs = ShaderStageMask::Compute;
    constexpr std::array bindings{
        BindGroupLayoutEntry{.binding = 0, .type = BindingType::CombinedImageSampler, .stages = cs},
        BindGroupLayoutEntry{.binding = 1, .type = BindingType::StorageTexture, .stages = cs},
        BindGroupLayoutEntry{.binding = 2, .type = BindingType::StorageTexture, .stages = cs}};
    // OceanSimulation occupies 80 bytes. Assemble reads only the first word (size).
    constexpr std::array<std::uint32_t, 20> simulation{side};
    const PushConstantRange push{.stages = cs, .size = sizeof(simulation)};
    const auto program =
        CreateProgram("scene_renderer.ocean_capillary_assemble", bindings, std::span{&push, 1});
    ASSERT_TRUE(program.IsOk()) << duct::FormatError(program.GetError());
    const auto p = program.Unwrap();
    const auto input = Texture({.width = side,
                                .height = side,
                                .format = Format::R32G32B32A32_SFloat,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(input.IsOk()) << duct::FormatError(input.GetError());
    constexpr auto outputUsage = TextureUsage::Storage | TextureUsage::TransferSrc;
    const auto slope = Texture(
        {.width = side, .height = side, .format = Format::R16G16_SFloat, .usage = outputUsage});
    ASSERT_TRUE(slope.IsOk()) << duct::FormatError(slope.GetError());
    const auto moments = Texture({.width = side,
                                  .height = side,
                                  .format = Format::R16G16B16A16_SFloat,
                                  .usage = outputUsage});
    ASSERT_TRUE(moments.IsOk()) << duct::FormatError(moments.GetError());
    const auto sampler = device_->CreateSampler({});
    ASSERT_TRUE(sampler.IsOk()) << duct::FormatError(sampler.GetError());
    samplers_.push_back(sampler.Unwrap());
    const std::array writes{
        BindGroupWrite{.bindGroup = p.group,
                       .binding = 0,
                       .type = BindingType::CombinedImageSampler,
                       .image = {.texture = input.Unwrap(), .sampler = sampler.Unwrap()}},
        BindGroupWrite{.bindGroup = p.group,
                       .binding = 1,
                       .type = BindingType::StorageTexture,
                       .storageTexture = {.texture = slope.Unwrap()}},
        BindGroupWrite{.bindGroup = p.group,
                       .binding = 2,
                       .type = BindingType::StorageTexture,
                       .storageTexture = {.texture = moments.Unwrap()}}};
    const auto bound = device_->UpdateBindGroup(writes);
    ASSERT_TRUE(bound.IsOk()) << duct::FormatError(bound.GetError());

    const std::vector samples(side * side, std::array{sx, sz, 0.0F, 0.0F});
    const auto bytes = std::as_bytes(std::span{samples});
    const auto upload = Buffer({.size = bytes.size(),
                                .usage = BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::CpuToGpu});
    const auto written = device_->WriteBuffer(upload, 0, bytes);
    ASSERT_TRUE(written.IsOk()) << duct::FormatError(written.GetError());
    const BufferTextureCopyRegion region{.width = side, .height = side};
    const auto uploaded = device_->CopyBufferToTexture(upload, input.Unwrap(), region);
    ASSERT_TRUE(uploaded.IsOk()) << duct::FormatError(uploaded.GetError());

    auto* cmd = BeginCommands();
    ASSERT_NE(cmd, nullptr);
    for (const auto texture : {slope.Unwrap(), moments.Unwrap()}) {
        const ResourceBarrierDesc transition{
            .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = texture},
            .before =
                kBackend == Backend::Vulkan ? ResourceState::Undefined : ResourceState::Common,
            .after = ResourceState::ShaderWrite};
        const auto transitioned = cmd->TransitionResources(std::span{&transition, 1});
        ASSERT_TRUE(transitioned.IsOk()) << duct::FormatError(transitioned.GetError());
    }
    const auto compute = [&]() -> duct::Result<void> {
        DUCT_TRY(cmd->SetComputePipeline(p.pipeline));
        DUCT_TRY(cmd->SetComputeBindGroup(0, p.layout, p.group));
        DUCT_TRY(cmd->PushConstants(p.layout, cs, 0, std::as_bytes(std::span{simulation})));
        DUCT_TRY(cmd->Dispatch(side / 8, side / 8, 1));
        return Finish(*cmd);
    }();
    ASSERT_TRUE(compute.IsOk()) << duct::FormatError(compute.GetError());

    const auto readback = Buffer({.size = side * side * 4 * sizeof(std::uint16_t),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    const auto read = [&](TextureHandle texture,
                          std::span<std::uint16_t> output) -> duct::Result<void> {
        DUCT_TRY(device_->CopyTextureToBuffer(texture, readback, region));
        return device_->ReadBuffer(readback, 0, std::as_writable_bytes(output));
    };
    std::vector<std::uint16_t> slopes(side * side * 2), secondMoments(side * side * 4);
    const auto slopeRead = read(slope.Unwrap(), slopes);
    ASSERT_TRUE(slopeRead.IsOk()) << duct::FormatError(slopeRead.GetError());
    const auto momentsRead = read(moments.Unwrap(), secondMoments);
    ASSERT_TRUE(momentsRead.IsOk()) << duct::FormatError(momentsRead.GetError());

    constexpr std::array expected{sx * sx, sx * sz, sz * sz, 0.0F};
    // Storage writes on both backends can truncate; allow one FP16 ULP per channel.
    constexpr std::array momentUlp{0x1p-14F, 0x1p-15F, 0x1p-16F, 0.0F};
    for (const auto y : {0U, 1U}) {
        for (const auto x : {0U, 1U}) {
            SCOPED_TRACE(::testing::Message() << "texel (" << x << ", " << y << ")");
            const auto i = y * side + x;
            const float sign = (x + y) % 2 == 0 ? 1.0F : -1.0F;
            EXPECT_NEAR(duct::math::HalfBitsToFloat(slopes[2 * i]), sign * sx, 0x1p-12F);
            EXPECT_NEAR(duct::math::HalfBitsToFloat(slopes[2 * i + 1]), sign * sz, 0x1p-13F);
            for (std::size_t c = 0; c < expected.size(); ++c)
                EXPECT_NEAR(duct::math::HalfBitsToFloat(secondMoments[4 * i + c]), expected[c],
                            momentUlp[c])
                    << "moment channel " << c;
        }
    }
}

TEST_F(StorageTextureContract, VolumeUploadAndMipStorageSurviveHistoryAndPlacedAbort) {
    namespace fg = duct::frame_graph;
    namespace transient = duct::render_transient_runtime;
    using duct::Result;
    constexpr auto cs = ShaderStageMask::Compute;
    constexpr auto queue = fg::FrameQueueIntent::Graphics;
    constexpr auto transfer = fg::FrameAccessStage::Transfer;
    constexpr auto compute = fg::FrameAccessStage::ComputeShader;
    constexpr auto usage = TextureUsage::TransferDst | TextureUsage::TransferSrc |
                           TextureUsage::Storage | TextureUsage::Sampled;
    constexpr auto format = Format::R16G16B16A16_SFloat;
    constexpr TextureDesc volume{.width = 17,
                                 .height = 9,
                                 .depth = 5,
                                 .mipLevels = 3,
                                 .format = format,
                                 .dimension = TextureDimension::Texture3D,
                                 .usage = usage};
    auto history = Texture(volume);
    ASSERT_TRUE(history.IsOk()) << history.GetError().Message();
    auto bad = volume;
    const auto limit = device_->GetFeatureProfile().limits.maxTexture3DDimension;
    ASSERT_GT(limit, 0U);
    bad.depth = limit + 1U;
    EXPECT_TRUE(device_->CreateTexture(bad).IsErr());
    EXPECT_TRUE(device_->GetPlacedTextureRequirements(bad, GpuMemoryDomain::DeviceLocal).IsErr());

    constexpr std::uint32_t pitch = 256, sliceRows = 4, slicePitch = pitch * sliceRows;
    const auto source = [&](float first, float second) {
        std::vector<std::byte> bytes(slicePitch * 2, std::byte{0xcd});
        for (unsigned z : {0U, 1U}) {
            const std::array texel{duct::math::FloatToHalfBits(z == 0 ? first : second),
                                   std::uint16_t{0}, std::uint16_t{0}, std::uint16_t{0}};
            for (unsigned y : {0U, 1U})
                for (unsigned x : {0U, 1U})
                    std::memcpy(bytes.data() + z * slicePitch + y * pitch + x * 8, texel.data(),
                                sizeof(texel));
        }
        auto buffer = Buffer({.size = bytes.size(),
                              .usage = BufferUsage::TransferSrc,
                              .memoryUsage = MemoryUsage::CpuToGpu});
        EXPECT_TRUE(device_->WriteBuffer(buffer, 0, bytes).IsOk());
        return buffer;
    };
    const auto lower = source(2, 6);
    const auto upper = source(10, 14);
    const auto uploaded = device_->CopyBufferToTexture(lower, history.Unwrap(),
                                                       {.bufferRowLength = pitch / 8,
                                                        .bufferImageHeight = sliceRows,
                                                        .offsetX = 2,
                                                        .offsetY = 1,
                                                        .offsetZ = 1,
                                                        .width = 2,
                                                        .height = 2,
                                                        .depth = 2});
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();

    constexpr BindGroupLayoutEntry writeBinding{.type = BindingType::StorageTexture, .stages = cs};
    constexpr std::array readBindings{
        BindGroupLayoutEntry{.type = BindingType::CombinedImageSampler, .stages = cs},
        BindGroupLayoutEntry{.binding = 1, .type = BindingType::StorageTexture, .stages = cs}};
    const auto write = CreateProgram("rhi.volume_texture_write", std::span{&writeBinding, 1});
    const auto read = CreateProgram("rhi.volume_texture_read", readBindings);
    ASSERT_TRUE(write.IsOk()) << write.GetError().Message();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    const auto sampler =
        device_->CreateSampler({.minFilter = FilterMode::Linear, .magFilter = FilterMode::Linear});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());

    auto gpu = duct::gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    transient::GpuRuntimeLedgerSink sink(gpu.Unwrap());
    transient::TransientResourcePool pool;
    ASSERT_TRUE(pool.Initialize(1).IsOk());
    const auto cleanup = [&](transient::TransientResourcePool* owner) {
        if (batch_) {
            EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
            batch_.reset();
        }
        device_->WaitIdle();
        const auto token =
            device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "volume cleanup");
        if (token.IsOk())
            owner->Destroy(*device_, sink, token.Unwrap());
        EXPECT_TRUE(token.IsOk()) << token.GetError().Message();
        gpu.Unwrap().CollectRetired();
        EXPECT_FALSE(gpu.Unwrap().CaptureLeakReport().HasLeaks());
    };
    const std::unique_ptr<transient::TransientResourcePool, decltype(cleanup)> guard(&pool,
                                                                                     cleanup);
    const auto readback = Buffer({.size = pitch * volume.height,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    auto singleMip = volume;
    singleMip.mipLevels = 1;
    auto copySource = Texture(singleMip);
    auto copyDestination = Texture(singleMip);
    ASSERT_TRUE(copySource.IsOk()) << copySource.GetError().Message();
    ASSERT_TRUE(copyDestination.IsOk()) << copyDestination.GetError().Message();
    ExpectInvalid(
        device_->CopyTextureToBuffer(copySource.Unwrap(), readback, {.width = 2, .height = 2}));
    enum class Work { WriteHistory, ReadHistory, Placed };
    const auto run = [&](Work work, bool abort) -> Result<void> {
        constexpr auto pixelsUsage =
            TextureUsage::Storage | TextureUsage::TransferSrc | TextureUsage::Sampled;
        DUCT_TRY_ASSIGN(auto pixels,
                        Texture({.width = 9, .format = Format::R32_SFloat, .usage = pixelsUsage}));
        fg::Graph graph;
        auto& b = graph.GetBuilder();
        const bool placed = work == Work::Placed;
        fg::TextureDesc volumeDesc{.width = volume.width,
                                   .height = volume.height,
                                   .depth = volume.depth,
                                   .mipLevels = volume.mipLevels,
                                   .dimension = volume.dimension,
                                   .usage = volume.usage,
                                   .format = volume.format};
        auto image = fg::kInvalidResourceHandle;
        if (placed) {
            DUCT_TRY_ASSIGN(image, b.CreateTexture(volumeDesc));
        } else {
            volumeDesc.importedOwnership = fg::ImportedResourceOwnership::ExternalOwner;
            volumeDesc.initialShaderReadStages = cs | ShaderStageMask::Fragment;
            image = b.ImportHistoryTexture("volume history", history.Unwrap(), volumeDesc,
                                           {.initialized = true,
                                            .initialState = ResourceState::ShaderRead,
                                            .lastProducedFrameSerial = 1});
        }
        const auto output =
            b.ImportTexture("volume samples", pixels,
                            {.width = 9,
                             .height = 1,
                             .usage = pixelsUsage,
                             .format = Format::R32_SFloat,
                             .initialState = ResourceState::Common,
                             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                             .outputKind = fg::FrameOutputKind::Offscreen,
                             .outputPolicy = fg::FrameOutputPolicy::SameFrame});
        if (work != Work::ReadHistory) {
            DUCT_TRY(
                b.BeginPass("upload volume", fg::PassType::Copy, [&](auto& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto dst,
                                    ctx.ResolveTexture(image, fg::FrameAccessIntent::Write));
                    TextureCopyRegion copy{.destinationOffsetX = 2,
                                           .destinationOffsetY = 1,
                                           .destinationOffsetZ = 1,
                                           .width = 2,
                                           .height = 2,
                                           .depth = 2,
                                           .slicePitch = slicePitch};
                    if (placed)
                        DUCT_TRY(ctx.commandList.CopyBufferToTexture(lower, 0, pitch, dst, copy));
                    copy.destinationOffsetZ = 3;
                    return ctx.commandList.CopyBufferToTexture(upper, 0, pitch, dst, copy);
                }));
            DUCT_TRY(b.Write(image, ResourceState::CopyDst, transfer, queue));
            DUCT_TRY(b.BeginPass(
                "write volume mip one", fg::PassType::Compute, [&](auto& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto dst,
                                    ctx.ResolveTexture(image, fg::FrameAccessIntent::Write));
                    DUCT_TRY(device_->UpdateBindGroup(
                        std::array{BindGroupWrite{.bindGroup = write.Unwrap().group,
                                                  .type = BindingType::StorageTexture,
                                                  .storageTexture = {dst, 1}}}));
                    auto& cmd = ctx.commandList;
                    DUCT_TRY(cmd.SetComputePipeline(write.Unwrap().pipeline));
                    DUCT_TRY(
                        cmd.SetComputeBindGroup(0, write.Unwrap().layout, write.Unwrap().group));
                    return cmd.Dispatch(8, 4, 2);
                }));
            DUCT_TRY(b.Write(image, ResourceState::ShaderWrite, compute, queue));
        }
        DUCT_TRY(
            b.BeginPass("sample volume", fg::PassType::Compute, [&](auto& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto src, ctx.ResolveTexture(image, fg::FrameAccessIntent::Read));
                DUCT_TRY(device_->UpdateBindGroup(
                    std::array{BindGroupWrite{.bindGroup = read.Unwrap().group,
                                              .type = BindingType::CombinedImageSampler,
                                              .image = {src, sampler.Unwrap()}},
                               BindGroupWrite{.bindGroup = read.Unwrap().group,
                                              .binding = 1,
                                              .type = BindingType::StorageTexture,
                                              .storageTexture = {pixels}}}));
                return Dispatch(ctx.commandList, read.Unwrap(), 9, 1);
            }));
        DUCT_TRY(b.Read(image, ResourceState::ShaderRead, compute, queue));
        DUCT_TRY(b.Write(output, ResourceState::ShaderWrite, compute, queue));
        DUCT_TRY(b.BeginPass(
            "read samples", fg::PassType::Copy,
            [&](auto& ctx) { return ctx.commandList.CopyTextureToBuffer(pixels, readback, pitch); },
            {.hasSideEffects = true}));
        DUCT_TRY(b.Read(output, ResourceState::CopySrc, transfer, queue));
        DUCT_TRY(graph.Compile());
        DUCT_TRY_ASSIGN(auto plan, graph.GetCompilePlan());
        DUCT_TRY_ASSIGN(auto rollback, device_->IssueCompletedRetirementToken(
                                           GpuQueueClass::Graphics, "volume rollback"));
        auto* cmd = BeginCommands();
        if (!cmd)
            return Result<void>::Err(ErrorCode::InvalidState, "No volume command list",
                                     duct::ErrorSubsystem::Rendering);
        if (work == Work::WriteHistory) {
            const RenderingAttachmentTarget src{.kind = RenderingAttachmentTargetKind::Texture,
                                                .texture = copySource.Unwrap()};
            const RenderingAttachmentTarget dst{.kind = RenderingAttachmentTargetKind::Texture,
                                                .texture = copyDestination.Unwrap()};
            const auto initial =
                kBackend == Backend::Vulkan ? ResourceState::Undefined : ResourceState::Common;
            const std::array barriers{
                ResourceBarrierDesc{
                    .texture = src, .before = initial, .after = ResourceState::CopySrc},
                ResourceBarrierDesc{
                    .texture = dst, .before = initial, .after = ResourceState::CopyDst}};
            DUCT_TRY(cmd->TransitionResources(barriers));
            ExpectInvalid(
                cmd->CopyTextureRegion(src, copyDestination.Unwrap(), {.width = 2, .height = 1}));
            ExpectInvalid(cmd->CopyTextureToBuffer(copySource.Unwrap(), readback, pitch));
        }
        DUCT_TRY(InitializeTexture(*cmd, pixels));
        const duct::render::FrameSlot slot{0};
        fg::Physicalization physicalization;
        if (placed) {
            DUCT_TRY_ASSIGN(auto allocations,
                            fg::BuildPhysicalizationPlan(plan.get(), *device_, {}));
            DUCT_TRY_ASSIGN(auto allocation,
                            transient::Physicalize(plan.get(), allocations, pool, *device_, sink,
                                                   slot, rollback,
                                                   {.deferRhiResourceRelease = true}));
            physicalization = std::move(allocation.physicalization);
            DUCT_TRY_ASSIGN(auto actual,
                            device_->GetTextureInfo(physicalization.textureHandles.at(image)));
            EXPECT_EQ(actual.depth, 5U);
            EXPECT_EQ(actual.dimension, TextureDimension::Texture3D);
        }
        DUCT_TRY(graph.Execute(*device_, *cmd, physicalization));
        if (abort) {
            DUCT_TRY(device_->AbortPresentationBatch(std::move(*batch_)));
            batch_.reset();
            return pool.AbortSlotResources(slot, *device_, sink, rollback);
        }
        GpuRetirementToken submitted;
        DUCT_TRY(Finish(*cmd, &submitted));
        if (placed)
            DUCT_TRY(pool.Submit(slot, sink, submitted));
        std::array<float, 9> observed{};
        DUCT_TRY(device_->ReadBuffer(readback, 0, std::as_writable_bytes(std::span{observed})));
        constexpr std::array expected{2.F, 6.F, 10.F, 14.F, 4.F, 8.F, 12.F, 16.F, 24.F};
        for (std::size_t i = 0; i < observed.size(); ++i)
            EXPECT_NEAR(observed[i], expected[i], 0.002F) << "sample " << i;
        return Result<void>::Ok();
    };
    for (const auto [work, abort] :
         {std::pair{Work::WriteHistory, false}, std::pair{Work::ReadHistory, false},
          std::pair{Work::Placed, true}, std::pair{Work::Placed, false}}) {
        SCOPED_TRACE(static_cast<unsigned>(work));
        const auto result = run(work, abort);
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    }
}

TEST_F(StorageTextureContract, WritesFiveMipsOnceAndBothShaderStagesReadEveryTexel) {
    namespace fg = duct::frame_graph;
    constexpr auto cs = ShaderStageMask::Compute;
    constexpr auto ps = ShaderStageMask::Fragment;
    constexpr auto queue = fg::FrameQueueIntent::Graphics;
    constexpr auto storage = TextureUsage::Sampled | TextureUsage::Storage;
    constexpr auto targetUsage =
        TextureUsage::ColorAttachment | TextureUsage::TransferSrc | TextureUsage::Sampled;
    constexpr std::uint32_t width = 32, rows = 43, samples = 1364;
    constexpr std::uint64_t bytes = samples * sizeof(float);
    const auto pitch = static_cast<std::uint32_t>(std::max<std::uint64_t>(
        width * sizeof(float), device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment));

    for (auto format : {Format::R16_SFloat, Format::R8_UNorm, Format::R8_UInt}) {
        SCOPED_TRACE(FormatName(format));
        auto supported = Texture({.format = format, .usage = storage});
        ASSERT_TRUE(supported.IsOk()) << supported.GetError().Message();
    }
    ExpectInvalid(
        device_->CreateTexture({.arrayLayers = 2, .format = Format::R32_SFloat, .usage = storage}));
    ExpectInvalid(device_->CreateTexture({.format = Format::R8G8B8A8_SRGB, .usage = storage}));
    const std::array collision{
        BindGroupLayoutEntry{
            .binding = 0, .type = BindingType::StorageBuffer, .stages = cs, .count = 2},
        BindGroupLayoutEntry{.binding = 1, .type = BindingType::StorageTexture, .stages = cs}};
    ExpectInvalid(device_->CreateBindGroupLayout({.bindings = collision}));

    auto source = Texture({.width = width,
                           .height = width,
                           .mipLevels = 5,
                           .format = Format::R32_SFloat,
                           .usage = storage});
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto color = Texture({.width = width,
                          .height = rows,
                          .format = Format::R32_SFloat,
                          .usage = targetUsage,
                          .optimizedClearValue = TextureOptimizedClearValue{}});
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();

    std::array<BindGroupLayoutEntry, 5> outputs{};
    for (std::uint32_t i = 0; i < outputs.size(); ++i)
        outputs[i] = {.binding = i, .type = BindingType::StorageTexture, .stages = cs};
    auto write = CreateProgram("rhi.storage_texture_write", outputs);
    ASSERT_TRUE(write.IsOk()) << write.GetError().Message();
    const std::array inputs{
        BindGroupLayoutEntry{.binding = 0, .type = BindingType::CombinedImageSampler, .stages = cs},
        BindGroupLayoutEntry{.binding = 1, .type = BindingType::StorageBuffer, .stages = cs}};
    auto read = CreateProgram("rhi.storage_texture_read", inputs);
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    const BindGroupLayoutEntry pixelInput{.type = BindingType::CombinedImageSampler, .stages = ps};
    auto draw = CreateProgram("rhi.storage_texture_sample", std::span{&pixelInput, 1}, {}, true);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    auto sampler = device_->CreateSampler({.maxLod = 4});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    samplers_.push_back(sampler.Unwrap());

    constexpr auto bufferUsage = BufferUsage::Storage | BufferUsage::TransferSrc;
    const auto data = Buffer({.size = bytes, .usage = bufferUsage});
    const auto csReadback = Buffer(
        {.size = bytes, .usage = BufferUsage::TransferDst, .memoryUsage = MemoryUsage::GpuToCpu});
    const auto psReadback = Buffer({.size = pitch * rows,
                                    .usage = BufferUsage::TransferDst,
                                    .memoryUsage = MemoryUsage::GpuToCpu});
    std::array<BindGroupWrite, 5> mipBinds{};
    for (std::uint32_t i = 0; i < mipBinds.size(); ++i)
        mipBinds[i] = {.bindGroup = write.Unwrap().group,
                       .binding = i,
                       .type = BindingType::StorageTexture,
                       .storageTexture = {source.Unwrap(), i}};
    auto bad = mipBinds[0];
    bad.storageTexture.baseMipLevel = 5;
    ExpectInvalid(device_->UpdateBindGroup(std::span{&bad, 1}));
    bad.storageTexture = {color.Unwrap(), 0};
    ExpectInvalid(device_->UpdateBindGroup(std::span{&bad, 1}));
    const std::array reads{
        BindGroupWrite{.bindGroup = read.Unwrap().group,
                       .type = pixelInput.type,
                       .image = {source.Unwrap(), sampler.Unwrap()}},
        BindGroupWrite{.bindGroup = read.Unwrap().group,
                       .binding = 1,
                       .type = BindingType::StorageBuffer,
                       .buffer = {.buffer = data, .range = bytes, .stride = sizeof(float)}},
        BindGroupWrite{.bindGroup = draw.Unwrap().group,
                       .type = pixelInput.type,
                       .image = {source.Unwrap(), sampler.Unwrap()}}};
    ASSERT_TRUE(device_->UpdateBindGroup(mipBinds).IsOk());
    ASSERT_TRUE(device_->UpdateBindGroup(reads).IsOk());

    for (bool first : {true, false}) {
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        if (first) {
            ASSERT_TRUE(InitializeTexture(*commands, source.Unwrap()).IsOk());
            ASSERT_TRUE(InitializeTexture(*commands, color.Unwrap()).IsOk());
        }
        fg::Graph graph;
        auto& b = graph.GetBuilder();
        const auto image = b.ImportTexture(
            "mip_image", source.Unwrap(),
            {.width = width,
             .height = width,
             .mipLevels = 5,
             .usage = storage,
             .format = Format::R32_SFloat,
             .initialState = first ? ResourceState::Common : ResourceState::ShaderRead,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = cs | ps,
             .finalShaderReadStages = cs | ps});
        const auto target = b.ImportTexture(
            "pixel_output", color.Unwrap(),
            {.width = width,
             .height = rows,
             .usage = targetUsage,
             .format = Format::R32_SFloat,
             .initialState = first ? ResourceState::Common : ResourceState::ShaderRead,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame});
        const auto values =
            b.ImportBuffer("compute_output", data,
                           {.sizeBytes = bytes,
                            .usage = bufferUsage,
                            .initialState = first ? ResourceState::Common : ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});

        const auto declare = [&]() -> duct::Result<void> {
            DUCT_TRY(b.BeginPass("one_dispatch", fg::PassType::Compute, [&](auto& ctx) {
                return Dispatch(ctx.commandList, write.Unwrap(), 4, 4);
            }));
            DUCT_TRY(b.Write(image, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                             queue));
            DUCT_TRY(b.BeginPass("compute_samples_mips", fg::PassType::Compute, [&](auto& ctx) {
                return Dispatch(ctx.commandList, read.Unwrap(), (samples + 63) / 64, 1);
            }));
            DUCT_TRY(b.Read(image, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                            queue));
            DUCT_TRY(b.Write(values, ResourceState::ShaderWrite,
                             fg::FrameAccessStage::ComputeShader, queue));
            DUCT_TRY(b.BeginPass(
                "fragment_samples_mips", fg::PassType::Graphics,
                [&](auto& ctx) -> duct::Result<void> {
                    auto& cmd = ctx.commandList;
                    RenderingInfo info;
                    info.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                                   .texture = color.Unwrap()};
                    info.colorAttachment.format = Format::R32_SFloat;
                    info.colorAttachment.finalState = ResourceState::ColorAttachment;
                    info.renderWidth = width;
                    info.renderHeight = rows;
                    info.transitionPolicy = RenderingTransitionPolicy::External;
                    DUCT_TRY(cmd.BeginRendering(info));
                    DUCT_TRY(cmd.SetViewport({.width = width, .height = rows}));
                    DUCT_TRY(cmd.SetScissor({.width = width, .height = rows}));
                    DUCT_TRY(cmd.SetPipeline(draw.Unwrap().pipeline));
                    DUCT_TRY(cmd.SetBindGroup(0, draw.Unwrap().layout, draw.Unwrap().group));
                    DUCT_TRY(cmd.Draw(3));
                    return cmd.EndRendering();
                }));
            DUCT_TRY(b.Read(image, ResourceState::ShaderRead, fg::FrameAccessStage::FragmentShader,
                            queue));
            DUCT_TRY(b.SetColorAttachment(target, LoadOp::Clear, StoreOp::Store));
            DUCT_TRY(b.BeginPass(
                "readback", fg::PassType::Copy,
                [&](auto& ctx) -> duct::Result<void> {
                    DUCT_TRY(ctx.commandList.CopyBufferRegion(data, 0, csReadback, 0, bytes));
                    return ctx.commandList.CopyTextureToBuffer(color.Unwrap(), psReadback, pitch);
                },
                {.hasSideEffects = true}));
            DUCT_TRY(b.Read(values, ResourceState::CopySrc, fg::FrameAccessStage::Transfer, queue));
            return b.Read(target, ResourceState::CopySrc, fg::FrameAccessStage::Transfer, queue);
        };
        const auto declared = declare();
        ASSERT_TRUE(declared.IsOk()) << declared.GetError().Message();
        const auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
        EXPECT_TRUE(std::ranges::any_of(
            graph.GetCompilePlan().Unwrap().get().barriers, [&](const auto& transition) {
                return transition.resource == image &&
                       transition.srcState == ResourceState::ShaderWrite &&
                       transition.dstState == ResourceState::ShaderRead &&
                       transition.dstShaderReadStages == (cs | ps);
            }));
        const auto executed = graph.Execute(*device_, *commands, {});
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        const auto finished = Finish(*commands);
        ASSERT_TRUE(finished.IsOk()) << finished.GetError().Message();
    }

    std::vector<float> compute(samples), pixels((pitch / sizeof(float)) * rows);
    ASSERT_TRUE(
        device_->ReadBuffer(csReadback, 0, std::as_writable_bytes(std::span{compute})).IsOk());
    ASSERT_TRUE(
        device_->ReadBuffer(psReadback, 0, std::as_writable_bytes(std::span{pixels})).IsOk());
    std::size_t index = 0;
    for (std::uint32_t mip = 0; mip < 5; ++mip) {
        const auto size = width >> mip;
        for (std::uint32_t y = 0; y < size; ++y) {
            for (std::uint32_t x = 0; x < size; ++x, ++index) {
                const float expected = float(mip * 32 + ((x + y * 3) & 15)) * .125F + .25F;
                ASSERT_EQ(compute[index], expected)
                    << "compute mip=" << mip << " x=" << x << " y=" << y;
                ASSERT_EQ(pixels[(index / width) * (pitch / sizeof(float)) + index % width],
                          expected)
                    << "fragment mip=" << mip << " x=" << x << " y=" << y;
            }
        }
    }
    EXPECT_EQ(index, samples);
    std::cout << "Five mips: " << index << " exact texels per shader stage after two submissions\n";
}

TEST_F(StorageTextureContract, ReadWriteOnR32UintConsumesPreviousDispatch) {
    namespace fg = duct::frame_graph;
    constexpr auto cs = ShaderStageMask::Compute;
    constexpr auto queue = fg::FrameQueueIntent::Graphics;
    constexpr auto usage = TextureUsage::Storage | TextureUsage::TransferSrc;
    constexpr std::uint32_t size = 8;
    const auto pitch = static_cast<std::uint32_t>(
        std::max<std::uint64_t>(size * sizeof(std::uint32_t),
                                device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
    const BindGroupLayoutEntry binding{.type = BindingType::StorageTexture, .stages = cs};
    const PushConstantRange push{.stages = cs, .size = sizeof(std::uint32_t)};
    auto program =
        CreateProgram("rhi.storage_texture_update", std::span{&binding, 1}, std::span{&push, 1});
    ASSERT_TRUE(program.IsOk()) << program.GetError().Message();
    namespace transient = duct::render_transient_runtime;
    namespace render = duct::render;
    auto gpu = duct::gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    transient::GpuRuntimeLedgerSink sink(gpu.Unwrap());
    auto lifecycle = render::FrameLifecycle::Create(
        {.framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1}});
    ASSERT_TRUE(lifecycle.IsOk()) << lifecycle.GetError().Message();
    transient::TransientResourcePool pool;
    ASSERT_TRUE(pool.Initialize(2).IsOk());
    ASSERT_TRUE(pool.SubscribeTo(lifecycle.Unwrap()).IsOk());
    const auto release = [&](transient::TransientResourcePool* live) {
        if (batch_) {
            auto abort = device_->AbortPresentationBatch(std::move(*batch_));
            EXPECT_TRUE(abort.IsOk()) << abort.GetError().Message();
            batch_.reset();
        }
        device_->WaitIdle();
        const auto complete =
            device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "Storage pool cleanup");
        if (complete.IsOk())
            live->Destroy(*device_, sink, complete.Unwrap());
        EXPECT_TRUE(complete.IsOk()) << complete.GetError().Message();
        gpu.Unwrap().CollectRetired();
    };
    std::unique_ptr<transient::TransientResourcePool, decltype(release)> cleanup(&pool, release);
    const auto output = Buffer({.size = pitch * size,
                                .usage = BufferUsage::TransferDst,
                                .memoryUsage = MemoryUsage::GpuToCpu});
    fg::Graph graph;
    auto& b = graph.GetBuilder();
    auto imageResult = b.CreateTexture({.width = size,
                                        .height = size,
                                        .usage = usage,
                                        .format = Format::R32_UInt,
                                        .debugName = "typed_storage"});
    ASSERT_TRUE(imageResult.IsOk()) << imageResult.GetError().Message();
    const auto image = imageResult.Unwrap();
    for (std::uint32_t update : {0U, 1U}) {
        auto added = b.BeginPass(
            update ? "update" : "seed", fg::PassType::Compute,
            [&, update](auto& ctx) -> duct::Result<void> {
                auto& commands = ctx.commandList;
                const auto active = program.Unwrap();
                if (update == 0) {
                    DUCT_TRY_ASSIGN(auto imageHandle,
                                    ctx.ResolveTexture(image, fg::FrameAccessIntent::Write));
                    DUCT_TRY(device_->UpdateBindGroup(std::array{BindGroupWrite{
                        .bindGroup = active.group,
                        .type = binding.type,
                        .storageTexture = {imageHandle, 0, StorageTextureAccess::ReadWrite}}}));
                }
                DUCT_TRY(commands.SetComputePipeline(active.pipeline));
                DUCT_TRY(commands.SetComputeBindGroup(0, active.layout, active.group));
                DUCT_TRY(commands.PushConstants(active.layout, cs, 0,
                                                std::as_bytes(std::span{&update, 1})));
                return commands.Dispatch(1, 1, 1);
            });
        ASSERT_TRUE(added.IsOk()) << added.GetError().Message();
        const auto usageResult = update ? b.ReadWriteStorage(image)
                                        : b.Write(image, ResourceState::ShaderWrite,
                                                  fg::FrameAccessStage::ComputeShader, queue);
        ASSERT_TRUE(usageResult.IsOk()) << usageResult.GetError().Message();
    }
    ASSERT_TRUE(b.BeginPass("readback", fg::PassType::Copy,
                            [&](auto& ctx) -> duct::Result<void> {
                                DUCT_TRY_ASSIGN(
                                    auto source,
                                    ctx.ResolveTexture(image, fg::FrameAccessIntent::Read));
                                return ctx.commandList.CopyTextureToBuffer(source, output, pitch);
                            },
                            {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        b.Read(image, ResourceState::CopySrc, fg::FrameAccessStage::Transfer, queue).IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    const auto& plan = graph.GetCompilePlan().Unwrap().get();
    EXPECT_TRUE(std::ranges::any_of(plan.barriers, [&](const auto& transition) {
        return transition.resource == image && transition.srcState == ResourceState::ShaderWrite &&
               transition.dstState == ResourceState::ShaderWrite;
    }));
    const auto allocations = fg::BuildPhysicalizationPlan(plan, *device_, {});
    ASSERT_TRUE(allocations.IsOk()) << allocations.GetError().Message();
    TextureHandle firstImage{};
    for (unsigned frame = 0; frame < 3; ++frame) {
        auto complete =
            device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "Storage pool frame");
        ASSERT_TRUE(complete.IsOk()) << complete.GetError().Message();
        render::FrameBeginDesc begin;
        begin.ownerToken = render::OwnerThreadToken{1};
        begin.outputSet.outputs.push_back(
            {.outputId = {"storage-test"},
             .surfaceId = {"surface"},
             .kind = render::OutputKind::Swapchain,
             .format = Format::R8G8B8A8_UNorm,
             .extent = {size, size},
             .extentPolicy = render::ViewportExtentPolicy::SameFrameLayoutResolved});
        auto token = lifecycle.Unwrap().BeginFrame(begin);
        ASSERT_TRUE(token.IsOk()) << token.GetError().Message();
        auto& frames = lifecycle.Unwrap();
        ASSERT_TRUE(frames.AcquireOutputs(token.Unwrap()).IsOk());
        ASSERT_TRUE(frames.BeginGraphBuild(token.Unwrap()).IsOk());
        const auto slot = token.Unwrap().GetFrameSlot().Unwrap();
        const auto serial = token.Unwrap().GetFrameSerial().Unwrap();
        auto* cmd = BeginCommands();
        ASSERT_NE(cmd, nullptr);
        auto placed = transient::Physicalize(plan, allocations.Unwrap(), pool, *device_, sink, slot,
                                             complete.Unwrap(), {.deferRhiResourceRelease = true});
        ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
        EXPECT_EQ(placed.Unwrap().reusedAllFromPool, frame == 2);
        const auto placedImage = placed.Unwrap().physicalization.textureHandles.at(image);
        if (frame == 0)
            firstImage = placedImage;
        if (frame == 2)
            EXPECT_EQ(placedImage, firstImage);
        const auto executed = graph.Execute(*device_, *cmd, placed.Unwrap().physicalization);
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        ASSERT_TRUE(frames.PrepareSubmission(token.Unwrap()).IsOk());
        GpuRetirementToken submitted;
        const auto finished = Finish(*cmd, &submitted);
        ASSERT_TRUE(finished.IsOk()) << finished.GetError().Message();
        const auto kept = pool.Submit(slot, sink, submitted);
        ASSERT_TRUE(kept.IsOk()) << kept.GetError().Message();
        ASSERT_TRUE(frames.ConfirmGpuSubmission(serial).IsOk());
        ASSERT_TRUE(frames.Present().IsOk());
        ASSERT_TRUE(frames.RetireFrame(serial).IsOk());
        ASSERT_TRUE(frames.MarkGpuFenceRetired(serial).IsOk());
        gpu.Unwrap().CollectRetired();
    }
    std::vector<std::uint32_t> values((pitch / sizeof(std::uint32_t)) * size);
    ASSERT_TRUE(device_->ReadBuffer(output, 0, std::as_writable_bytes(std::span{values})).IsOk());
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x)
            ASSERT_EQ(values[y * (pitch / sizeof(std::uint32_t)) + x],
                      (0x01000000U + y * size + x) * 5U + 11U);
    std::cout << "R32_UInt UAV chain: 64 exact values, first=" << values[0] << '\n';
}

TEST_F(RhiResourceContract, ComputeStorageWritesCopyAndReadBackThroughFrameGraph) {
    namespace fg = duct::frame_graph;
    constexpr std::uint32_t count = 130;
    constexpr std::uint64_t byteCount = count * 16;
    const auto offset = std::max<std::uint64_t>(
        16, device_->GetFeatureProfile().limits.dynamicStorageBufferOffsetAlignment);
    const auto pitch = std::max<std::uint64_t>(
        4, device_->GetFeatureProfile().limits.textureUploadRowPitchAlignment);
    const auto output = Buffer({.size = byteCount + offset,
                                .usage = BufferUsage::Storage | BufferUsage::TransferSrc,
                                .memoryUsage = MemoryUsage::GpuOnly});
    const auto readback = Buffer({.size = byteCount + 32,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    const auto upload = Buffer(
        {.size = pitch, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu});
    const std::array texel{std::byte{73}, std::byte{0}, std::byte{0}, std::byte{255}};
    std::vector<std::byte> padded(pitch);
    std::copy(texel.begin(), texel.end(), padded.begin());
    ASSERT_TRUE(device_->WriteBuffer(upload, 0, padded).IsOk());
    auto texture =
        device_->CreateTexture({.width = 1,
                                .height = 1,
                                .format = Format::R8G8B8A8_UNorm,
                                .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    textures_.push_back(texture.Unwrap());
    ASSERT_TRUE(
        device_
            ->CopyBufferToTexture(
                upload, texture.Unwrap(),
                {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4), .width = 1, .height = 1})
            .IsOk());
    auto sampler = device_->CreateSampler({});
    ASSERT_TRUE(sampler.IsOk());
    samplers_.push_back(sampler.Unwrap());
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const duct::shader::VariantKey key{.shader = duct::shader::Id{"rhi.storage_buffer"},
                                       .variant = "default",
                                       .entryPoint = duct::shader::EntryPointId{"main"}};
    auto variant = library.Unwrap().FindVariantStage(key, duct::shader::Stage::Compute, kBackend);
    ASSERT_TRUE(variant.IsOk()) << variant.GetError().Message();
    const auto& data = variant.Unwrap();
    ASSERT_EQ(data.reflection.resources.size(), 2U);
    ASSERT_EQ(data.reflection.resources[0].type, BindingType::StorageBuffer);
    auto shader = device_->CreateShaderModule({.format = data.bytecode.format,
                                               .stage = ShaderStage::Compute,
                                               .bytecode = data.bytecode.bytes,
                                               .entryPoint = "main"});
    ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
    shaders_.push_back(shader.Unwrap());
    const std::array entries{BindGroupLayoutEntry{.binding = 0,
                                                  .type = BindingType::StorageBuffer,
                                                  .stages = ShaderStageMask::Compute},
                             BindGroupLayoutEntry{.binding = 1,
                                                  .type = BindingType::CombinedImageSampler,
                                                  .stages = ShaderStageMask::Compute}};
    auto groupLayout = device_->CreateBindGroupLayout({.bindings = entries});
    ASSERT_TRUE(groupLayout.IsOk()) << groupLayout.GetError().Message();
    bindGroupLayouts_.push_back(groupLayout.Unwrap());
    const PushConstantRange push{.stages = ShaderStageMask::Compute, .size = 16};
    auto layout =
        device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
                                       .pushConstantRanges = std::span{&push, 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    auto pipeline = device_->CreateComputePipeline(
        {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
    ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
    computePipelines_.push_back(pipeline.Unwrap());
    auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
    ASSERT_TRUE(group.IsOk());
    bindGroups_.push_back(group.Unwrap());
    const std::array writes{
        BindGroupWrite{
            .bindGroup = group.Unwrap(),
            .binding = 0,
            .type = BindingType::StorageBuffer,
            .buffer = {.buffer = output, .offset = offset, .range = byteCount, .stride = 16}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 1,
                       .type = BindingType::CombinedImageSampler,
                       .image = {.texture = texture.Unwrap(), .sampler = sampler.Unwrap()}}};
    auto invalid = writes[0];
    invalid.buffer.stride = 0;
    ExpectInvalid(device_->UpdateBindGroup(std::span{&invalid, 1}));
    invalid = writes[0];
    invalid.buffer.range += 16;
    ExpectInvalid(device_->UpdateBindGroup(std::span{&invalid, 1}));
    auto updated = device_->UpdateBindGroup(writes);
    ASSERT_TRUE(updated.IsOk()) << updated.GetError().Message();
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    EXPECT_TRUE(commands->Dispatch(1, 1, 1).IsErr());
    ASSERT_TRUE(commands->SetComputePipeline(pipeline.Unwrap()).IsOk());
    ExpectInvalid(commands->Dispatch(0, 1, 1));
    ExpectInvalid(commands->Dispatch(65536, 1, 1));
    EXPECT_TRUE(commands->SetComputeBindGroup(0, {}, group.Unwrap()).IsErr());
    auto badCopy = commands->CopyBufferRegion(output, byteCount + offset, readback, 0, 16);
    ExpectInvalid(badCopy);
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto storage =
        builder.ImportBuffer("compute_output", output,
                             {.sizeBytes = byteCount + offset,
                              .usage = BufferUsage::Storage | BufferUsage::TransferSrc,
                              .initialState = ResourceState::Common,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto destination =
        builder.ImportBuffer("compute_readback", readback,
                             {.sizeBytes = byteCount + 32,
                              .usage = BufferUsage::TransferDst,
                              .memoryUsage = MemoryUsage::GpuToCpu,
                              .initialState = ResourceState::CopyDst,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto sampled =
        builder.ImportTexture("compute_sampled", texture.Unwrap(),
                              {.width = 1,
                               .height = 1,
                               .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
                               .format = Format::R8G8B8A8_UNorm,
                               .initialState = ResourceState::ShaderRead,
                               .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                               .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                               .outputKind = fg::FrameOutputKind::Offscreen,
                               .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    for (std::uint32_t phase = 0; phase < 2; ++phase) {
        ASSERT_TRUE(
            builder
                .BeginPass(phase == 0 ? "initialize_storage" : "accumulate_storage",
                           fg::PassType::Compute,
                           [&, phase](fg::ExecuteContext& context) -> duct::Result<void> {
                               DUCT_TRY(context.commandList.SetComputePipeline(pipeline.Unwrap()));
                               DUCT_TRY(context.commandList.SetComputeBindGroup(0, layout.Unwrap(),
                                                                                group.Unwrap()));
                               const std::array<std::uint32_t, 4> parameters{17, phase, count, 0};
                               DUCT_TRY(context.commandList.PushConstants(
                                   layout.Unwrap(), ShaderStageMask::Compute, 0,
                                   std::as_bytes(std::span{parameters})));
                               return context.commandList.Dispatch(3, 1, 1);
                           },
                           {.hasSideEffects = true})
                .IsOk());
        ASSERT_TRUE(builder
                        .Write(storage, ResourceState::ShaderWrite,
                               fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                        .IsOk());
        ASSERT_TRUE(builder
                        .Read(sampled, ResourceState::ShaderRead,
                              fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                        .IsOk());
    }
    ASSERT_TRUE(builder
                    .BeginPass("copy_compute_output", fg::PassType::Copy,
                               [&](fg::ExecuteContext& context) -> duct::Result<void> {
                                   return context.commandList.CopyBufferRegion(
                                       output, offset, readback, 32, byteCount);
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                          fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(destination, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                           fg::FrameQueueIntent::Graphics)
                    .IsOk());
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk());
    EXPECT_TRUE(std::any_of(plan.Unwrap().get().barriers.begin(),
                            plan.Unwrap().get().barriers.end(), [](const auto& barrier) {
                                return barrier.srcState == ResourceState::ShaderWrite &&
                                       barrier.dstState == ResourceState::ShaderWrite;
                            }));
    EXPECT_TRUE(std::any_of(plan.Unwrap().get().barriers.begin(),
                            plan.Unwrap().get().barriers.end(), [](const auto& barrier) {
                                return barrier.srcState == ResourceState::ShaderRead &&
                                       barrier.dstState == ResourceState::ShaderRead &&
                                       barrier.dstShaderReadStages == ShaderStageMask::Compute;
                            }));
    auto executed = graph.Execute(*device_, *commands, {});
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    auto info = device_->GetPresentationTargetInfo(target_);
    ASSERT_TRUE(info.IsOk());
    RenderingInfo rendering;
    rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                        .presentationTarget = target_};
    rendering.colorAttachment.format = info.Unwrap().colorFormat;
    rendering.colorAttachment.finalState = ResourceState::Present;
    rendering.renderWidth = info.Unwrap().width;
    rendering.renderHeight = info.Unwrap().height;
    ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
    EXPECT_TRUE(commands->Dispatch(1, 1, 1).IsErr());
    ASSERT_TRUE(commands->EndRendering().IsOk());
    ASSERT_TRUE(commands->End().IsOk());
    auto submitted = device_->SubmitAndPresent(std::move(*batch_), *commands);
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    std::vector<std::uint32_t> values(count * 4);
    auto read = device_->ReadBuffer(readback, 32, std::as_writable_bytes(std::span{values}));
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    for (std::uint32_t i = 0; i < count; ++i) {
        EXPECT_EQ(values[i * 4], 2 * (i * 3 + 17)) << i;
        EXPECT_EQ(values[i * 4 + 1], 146U) << i;
        EXPECT_EQ(values[i * 4 + 2], 2 * (i ^ 0x5a5a)) << i;
        EXPECT_EQ(values[i * 4 + 3], 0x81bd95fcU) << i;
    }
}

} // namespace
