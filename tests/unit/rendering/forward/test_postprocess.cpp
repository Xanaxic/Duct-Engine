#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include <type_traits>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::frame_graph::Graph;
using duct::frame_graph::kInvalidResourceHandle;
using duct::postprocess::AddTonemapPass;
using duct::postprocess::BindTonemapPassInput;
using duct::postprocess::CreateTonemapInputBinding;
using duct::postprocess::CreateTonemapProgram;
using duct::postprocess::DestroyTonemapPassResources;
using duct::postprocess::Image;
using duct::postprocess::TonemapInputBinding;
using duct::postprocess::TonemapPassCreateDesc;
using duct::postprocess::TonemapPassDesc;
using duct::postprocess::TonemapPassResources;
using duct::rhi::Backend;
using duct::rhi::BindGroupHandle;
using duct::rhi::CommandList;
using duct::rhi::Format;
using duct::rhi::PipelineHandle;
using duct::rhi::RenderingAttachmentTargetKind;
using duct::rhi::RenderingInfo;
using duct::rhi::ResourceState;
using duct::rhi::SamplerHandle;
using duct::rhi::ShaderBytecodeFormat;
using duct::rhi::ShaderStageMask;
using duct::rhi::TextureHandle;
using duct::tests::rendering::CreateMockSampledTexture;
using duct::tests::rendering::MockDevice;

class PostprocessCommandList final : public CommandList {
  public:
    auto ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto Begin() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto End() -> duct::Result<void> override { return duct::Result<void>::Ok(); }

    auto BeginRendering(const RenderingInfo& info) -> duct::Result<void> override {
        ++beginRenderingCount;
        lastRenderingInfo = info;
        return duct::Result<void>::Ok();
    }

    auto EndRendering() -> duct::Result<void> override {
        ++endRenderingCount;
        return duct::Result<void>::Ok();
    }

    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc>)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                             const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        bufferTextureCopies.push_back({src, srcOffset, rowPitch, dst, region});
        return duct::Result<void>::Ok();
    }
    struct BufferTextureCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t offset;
        std::uint32_t rowPitch;
        duct::rhi::TextureHandle dst;
        duct::rhi::TextureCopyRegion region;
    };
    std::vector<BufferTextureCopy> bufferTextureCopies;

    auto CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                           TextureHandle destination, const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        return duct::rhi::ValidateTextureCopyRegion(source, destination, region);
    }

    auto SetPipeline(PipelineHandle pipeline) -> duct::Result<void> override {
        lastPipeline = pipeline;
        if (failSetPipeline) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "PostprocessCommandList: forced SetPipeline failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }

    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override {
        ++viewportCount;
        return duct::Result<void>::Ok();
    }

    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override {
        ++scissorCount;
        return duct::Result<void>::Ok();
    }

    auto SetVertexBufferAt(std::uint32_t, duct::rhi::BufferHandle, std::uint64_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto SetIndexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto SetBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                      BindGroupHandle bindGroup) -> duct::Result<void> override {
        lastBindGroupIndex = groupIndex;
        lastPipelineLayout = pipelineLayout;
        lastBindGroup = bindGroup;
        return duct::Result<void>::Ok();
    }

    auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
              std::uint32_t firstInstance) -> duct::Result<void> override {
        lastVertexCount = vertexCount;
        lastInstanceCount = instanceCount;
        lastFirstVertex = firstVertex;
        lastFirstInstance = firstInstance;
        if (failDraw) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "PostprocessCommandList: forced Draw failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }

    auto DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages, std::uint32_t offset,
                       std::span<const std::byte> data) -> duct::Result<void> override {
        lastPushPipelineLayout = pipelineLayout;
        lastPushStages = stages;
        lastPushOffset = offset;
        lastPushSize = data.size();
        return duct::Result<void>::Ok();
    }

    std::uint32_t beginRenderingCount = 0;
    std::uint32_t endRenderingCount = 0;
    std::uint32_t viewportCount = 0;
    std::uint32_t scissorCount = 0;
    // Configurable failure injection points: when set, the corresponding call
    // returns Err so tests can verify the pass still closes its rendering scope
    // (calls EndRendering) on a mid-pass failure after BeginRendering succeeded.
    bool failSetPipeline = false;
    bool failDraw = false;
    RenderingInfo lastRenderingInfo{};
    PipelineHandle lastPipeline{};
    PipelineHandle lastPipelineLayout{};
    PipelineHandle lastPushPipelineLayout{};
    BindGroupHandle lastBindGroup{};
    std::uint32_t lastBindGroupIndex = 0;
    ShaderStageMask lastPushStages = ShaderStageMask::None;
    std::uint32_t lastPushOffset = 0;
    std::size_t lastPushSize = 0;
    std::uint32_t lastVertexCount = 0;
    std::uint32_t lastInstanceCount = 0;
    std::uint32_t lastFirstVertex = 0;
    std::uint32_t lastFirstInstance = 0;
};

[[nodiscard]] auto MakeTestSpirvBytes() -> std::array<std::byte, 4> {
    std::array<std::byte, 4> bytes{};
    const std::uint32_t magic = 0x07230203;
    std::memcpy(bytes.data(), &magic, sizeof(magic));
    return bytes;
}

[[nodiscard]] auto MakeTestDxilBytes() -> std::array<std::byte, 4> {
    return {std::byte{'D'}, std::byte{'X'}, std::byte{'B'}, std::byte{'C'}};
}

[[nodiscard]] auto MakeTonemapCreateDesc(std::span<const std::byte> shaderBytes,
                                         Format outputFormat = Format::B8G8R8A8_SRGB)
    -> TonemapPassCreateDesc {
    TonemapPassCreateDesc desc;
    desc.vertexShader.format = ShaderBytecodeFormat::Spirv;
    desc.vertexShader.bytecode = shaderBytes;
    desc.vertexShader.debugName = "test_tonemap_vert";
    desc.fragmentShader.format = ShaderBytecodeFormat::Spirv;
    desc.fragmentShader.bytecode = shaderBytes;
    desc.fragmentShader.debugName = "test_tonemap_frag";
    desc.outputFormat = outputFormat;
    return desc;
}

struct TonemapTestResources {
    TonemapPassResources program;
    TonemapInputBinding input;
};

[[nodiscard]] auto MakeResources(Format outputFormat = Format::B8G8R8A8_SRGB,
                                 TextureHandle boundSceneColor = TextureHandle{1, 1})
    -> TonemapTestResources {
    TonemapTestResources resources;
    resources.program.vertexShader = duct::rhi::ShaderHandle{1, 1};
    resources.program.fragmentShader = duct::rhi::ShaderHandle{2, 1};
    resources.program.bindGroupLayout = duct::rhi::BindGroupLayoutHandle{3, 1};
    resources.input.bindGroup = BindGroupHandle{4, 1};
    resources.program.sceneColorSampler = SamplerHandle{5, 1};
    resources.input.boundSceneColor = boundSceneColor;
    resources.program.pipelineLayout = PipelineHandle{6, 1};
    resources.program.pipeline = PipelineHandle{7, 1};
    resources.program.outputFormat = outputFormat;
    return resources;
}

[[nodiscard]] auto MakeDesc(TextureHandle texture = TextureHandle{1, 1},
                            Format outputFormat = Format::B8G8R8A8_SRGB) -> TonemapPassDesc {
    TonemapPassDesc desc;
    desc.hdrInput = Image{
        .texture = texture,
        .resource = kInvalidResourceHandle,
        .width = 1920,
        .height = 1080,
        .format = Format::R16G16B16A16_SFloat,
        .initialState = duct::rhi::ResourceState::ShaderRead,
    };
    desc.ldrOutput = Image{
        .resource = kInvalidResourceHandle,
        .width = 1920,
        .height = 1080,
        .format = outputFormat,
        .initialState = duct::rhi::ResourceState::Present,
    };
    desc.exposure = 1.0F;
    return desc;
}

[[nodiscard]] auto MakeImportedImageDesc(const Image& image,
                                         duct::frame_graph::FrameOutputKind outputKind)
    -> duct::frame_graph::TextureDesc {
    return duct::frame_graph::TextureDesc{
        .width = image.width,
        .height = image.height,
        .format = image.format,
        .initialState = image.initialState,
        .debugName = "postprocess_test_image",
        .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
        .lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent,
        .outputKind = outputKind,
        .outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame,
    };
}

void DeclarePresentationOutput(Graph& graph, TonemapPassDesc& desc) {
    const duct::rhi::PresentationTargetHandle target{0, 1};
    const duct::rhi::PresentationTargetInfo info{
        .windowId = duct::platform::WindowId{0, 1},
        .colorFormat = desc.ldrOutput.format,
        .width = desc.ldrOutput.width,
        .height = desc.ldrOutput.height,
        .actualPresentMode = duct::rhi::PresentMode::Fifo,
        .pacingRole = duct::rhi::PresentationPacingRole::PrimaryFramePacer,
    };
    const duct::rhi::FrameResourceContext frame{
        .frameSlot = 1,
        .framesInFlight = 2,
        .frameSerial = 7,
    };
    auto imported = graph.GetBuilder().ImportPresentationTarget("primary_presentation_target",
                                                                target, info, frame);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    desc.ldrOutput.resource = imported.Unwrap();
}

[[nodiscard]] auto CreateTestGpuRuntime(MockDevice& device)
    -> duct::Result<duct::gpu_runtime::Runtime> {
    return duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{
        .device = &device,
        .debugName = "postprocess_test_gpu_runtime",
    });
}

void DestroyResourcesForTest(duct::gpu_runtime::Runtime& runtime, TonemapTestResources& resources) {
    auto token = runtime.GetDevice().IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "postprocess_test_destroy");
    ASSERT_TRUE(token.IsOk()) << token.GetError().Message();
    auto retireInput = runtime.RetireBindGroup(resources.input.bindGroup, token.Unwrap());
    ASSERT_TRUE(retireInput.IsOk()) << retireInput.GetError().Message();
    resources.input = {};
    auto destroy = DestroyTonemapPassResources(runtime, resources.program, token.Unwrap());
    EXPECT_TRUE(destroy.IsOk()) << destroy.GetError().Message();
}

TEST(Postprocess, ValidDescAddsPass) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    DeclarePresentationOutput(graph, desc);

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsOk());
    auto output = result.Unwrap();
    EXPECT_TRUE(output.resource != kInvalidResourceHandle);
    EXPECT_TRUE(output.width == desc.ldrOutput.width);
    EXPECT_TRUE(output.height == desc.ldrOutput.height);
    EXPECT_TRUE(output.format == desc.ldrOutput.format);
    EXPECT_TRUE(graph.Compile().IsOk());
}

TEST(Postprocess, TonemapPassDeclaresFrameGraphReadAndOutputAttachment) {
    Graph graph;
    auto& builder = graph.GetBuilder();
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.texture = TextureHandle{77, 1};
    desc.ldrOutput.initialState = duct::rhi::ResourceState::Common;
    const auto hdrResource = builder.ImportTexture(
        "SceneColor", desc.hdrInput.texture,
        MakeImportedImageDesc(desc.hdrInput, duct::frame_graph::FrameOutputKind::Offscreen));
    const auto ldrResource = builder.ImportTexture(
        "ViewportColor", desc.ldrOutput.texture,
        MakeImportedImageDesc(desc.ldrOutput, duct::frame_graph::FrameOutputKind::Viewport));
    desc.hdrInput.resource = hdrResource;
    desc.ldrOutput.resource = ldrResource;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();

    const auto& compiledPlan = plan.Unwrap().get();
    ASSERT_EQ(compiledPlan.passes.size(), 1U);
    const auto& tonemap = compiledPlan.passes[0];
    EXPECT_EQ(tonemap.name, "tonemap");
    const auto reads = duct::frame_graph::GetReads(tonemap);
    ASSERT_EQ(reads.size(), 1U);
    EXPECT_EQ(reads[0].resource, hdrResource);
    EXPECT_EQ(reads[0].state, ResourceState::ShaderRead);
    const auto colorAttachments = duct::frame_graph::GetColorAttachments(tonemap);
    ASSERT_EQ(colorAttachments.size(), 1U);
    EXPECT_EQ(colorAttachments[0].resource, ldrResource);
    EXPECT_EQ(compiledPlan.resources[0].lastReaderPassIndex, 0U);
    EXPECT_EQ(compiledPlan.resources[1].firstWriterPassIndex, 0U);
}

TEST(Postprocess, DeclaredHdrInputBindsAfterGraphBuildAndBeforeExecution) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    auto resourceResult = CreateTonemapProgram(runtime, MakeTonemapCreateDesc(shaderBytes));
    ASSERT_TRUE(resourceResult.IsOk()) << resourceResult.GetError().Message();
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};

    Graph graph;
    auto& builder = graph.GetBuilder();
    auto desc = MakeDesc();
    desc.hdrInput.texture.Reset();
    auto hdrResource = builder.CreateTexture(duct::frame_graph::TextureDesc{
        .width = desc.hdrInput.width,
        .height = desc.hdrInput.height,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = desc.hdrInput.format,
        .debugName = "declared_tonemap_hdr_input",
    });
    ASSERT_TRUE(hdrResource.IsOk()) << hdrResource.GetError().Message();
    desc.hdrInput.resource = hdrResource.Unwrap();
    auto producer = builder.BeginPass(
        "declared_hdr_producer", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
    ASSERT_TRUE(producer.IsOk()) << producer.GetError().Message();
    auto producerAttachment = builder.SetColorAttachment(
        desc.hdrInput.resource, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    ASSERT_TRUE(producerAttachment.IsOk()) << producerAttachment.GetError().Message();
    DeclarePresentationOutput(graph, desc);

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(addResult.IsOk()) << addResult.GetError().Message();
    auto compileResult = graph.Compile();
    ASSERT_TRUE(compileResult.IsOk()) << compileResult.GetError().Message();

    const auto physicalHdr = CreateMockSampledTexture(device);
    duct::frame_graph::Physicalization physicalization;
    physicalization.textureHandles.emplace(desc.hdrInput.resource, physicalHdr);
    PostprocessCommandList commandList;
    auto unboundExecute = graph.Execute(device, commandList, physicalization);
    ASSERT_TRUE(unboundExecute.IsErr())
        << "Tonemap execution accepted a declared HDR input without a physical binding";
    EXPECT_EQ(unboundExecute.GetError().Code(), ErrorCode::InvalidState);

    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, physicalHdr);
    ASSERT_TRUE(bindResult.IsOk()) << bindResult.GetError().Message();
    auto boundExecute = graph.Execute(device, commandList, physicalization);
    ASSERT_TRUE(boundExecute.IsOk()) << boundExecute.GetError().Message();
    EXPECT_EQ(device.GetUpdateBindGroupCount(), 1U);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, TonemapPassExecutesGraphicsCommands) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    PostprocessCommandList commandList;
    Graph graph;
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    auto resourceResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(resourceResult.IsOk());
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    auto desc = MakeDesc(CreateMockSampledTexture(device));
    desc.exposure = 0.5F;
    DeclarePresentationOutput(graph, desc);
    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, desc.hdrInput.texture);
    EXPECT_TRUE(bindResult.IsOk());

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    EXPECT_TRUE(addResult.IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList, {});
    EXPECT_TRUE(executeResult.IsOk());

    EXPECT_TRUE(device.GetUpdateBindGroupCount() == 1);
    const auto& writes = device.GetBindGroupWrites(resources.input.bindGroup);
    EXPECT_TRUE(writes.size() == 1);
    EXPECT_TRUE(writes[0].image.texture == desc.hdrInput.texture);
    EXPECT_TRUE(writes[0].image.sampler == resources.program.sceneColorSampler);
    EXPECT_TRUE(commandList.beginRenderingCount == 1);
    EXPECT_TRUE(commandList.endRenderingCount == 1);
    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.format == desc.ldrOutput.format);
    EXPECT_TRUE(commandList.lastRenderingInfo.transitionPolicy ==
                duct::rhi::RenderingTransitionPolicy::External);
    EXPECT_TRUE(commandList.lastRenderingInfo.renderWidth == desc.ldrOutput.width);
    EXPECT_TRUE(commandList.lastRenderingInfo.renderHeight == desc.ldrOutput.height);
    EXPECT_TRUE(commandList.lastPipeline == resources.program.pipeline);
    EXPECT_TRUE(commandList.viewportCount == 1);
    EXPECT_TRUE(commandList.scissorCount == 1);
    EXPECT_TRUE(commandList.lastBindGroup == resources.input.bindGroup);
    EXPECT_TRUE(commandList.lastBindGroupIndex == 0);
    EXPECT_TRUE(commandList.lastPushPipelineLayout == resources.program.pipelineLayout);
    EXPECT_TRUE(commandList.lastPushStages == ShaderStageMask::Fragment);
    EXPECT_TRUE(commandList.lastPushOffset == 0);
    EXPECT_EQ(commandList.lastPushSize, sizeof(float) + sizeof(std::uint32_t));
    EXPECT_TRUE(commandList.lastVertexCount == 3);
    EXPECT_TRUE(commandList.lastInstanceCount == 1);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, InvalidHdrTextureFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc(TextureHandle{});

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, InvalidResourcesFail) {
    Graph graph;
    TonemapTestResources resources;
    auto desc = MakeDesc();
    DeclarePresentationOutput(graph, desc);

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, UnboundInputFails) {
    Graph graph;
    auto resources = MakeResources(Format::B8G8R8A8_SRGB, TextureHandle{});
    auto desc = MakeDesc();
    DeclarePresentationOutput(graph, desc);

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, OutputFormatMismatchFails) {
    Graph graph;
    auto resources = MakeResources(Format::R8G8B8A8_UNorm);
    auto desc = MakeDesc(TextureHandle{1, 1}, Format::B8G8R8A8_SRGB);
    DeclarePresentationOutput(graph, desc);

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, ZeroHdrInputWidthFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.width = 0;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, ZeroHdrInputHeightFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.height = 0;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, ZeroLdrOutputWidthFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.width = 0;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, ZeroLdrOutputHeightFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.height = 0;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, MismatchedDimensionsFail) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.width = 1280;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, UndefinedHdrInputFormatFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.format = Format::Undefined;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, UndefinedLdrOutputFormatFails) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.format = Format::Undefined;

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, PostProcessImageDefaults) {
    Image img;
    EXPECT_TRUE(!img.texture.IsValid());
    EXPECT_TRUE(img.resource == kInvalidResourceHandle);
    EXPECT_TRUE(img.width == 0);
    EXPECT_TRUE(img.height == 0);
    EXPECT_TRUE(img.format == Format::Undefined);
    EXPECT_TRUE(img.initialState == ResourceState::Undefined);
}

TEST(Postprocess, PostProcessImageExplicitInit) {
    Image img{
        .texture = TextureHandle{42, 7},
        .resource = 99,
        .width = 1920,
        .height = 1080,
        .format = Format::B8G8R8A8_SRGB,
        .initialState = ResourceState::ShaderRead,
    };
    EXPECT_TRUE(img.texture == TextureHandle(42, 7));
    EXPECT_TRUE(img.resource == 99);
    EXPECT_TRUE(img.width == 1920);
    EXPECT_TRUE(img.height == 1080);
    EXPECT_TRUE(img.format == Format::B8G8R8A8_SRGB);
    EXPECT_TRUE(img.initialState == ResourceState::ShaderRead);
}

TEST(Postprocess, TonemapPassDescDefaults) {
    TonemapPassDesc desc;
    EXPECT_TRUE(!desc.hdrInput.texture.IsValid());
    EXPECT_TRUE(desc.hdrInput.resource == kInvalidResourceHandle);
    EXPECT_TRUE(desc.ldrOutput.resource == kInvalidResourceHandle);
    EXPECT_TRUE(desc.exposure == 1.0F);
}

TEST(Postprocess, CreateAndDestroyResources) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);

    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsOk());
    auto program = createResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    EXPECT_TRUE(resources.program.pipeline.IsValid());
    EXPECT_TRUE(resources.program.pipelineLayout.IsValid());
    EXPECT_TRUE(resources.input.bindGroup.IsValid());
    EXPECT_TRUE(resources.program.sceneColorSampler.IsValid());
    EXPECT_TRUE(!resources.input.boundSceneColor.IsValid());
    EXPECT_TRUE(resources.program.outputFormat == Format::B8G8R8A8_SRGB);
    EXPECT_TRUE(device.GetAllocateBindGroupCount() == 1);
    EXPECT_TRUE(device.GetSamplerCreateCount() == 1);

    const auto bindGroupIndex = resources.input.bindGroup.index;
    const auto samplerIndex = resources.program.sceneColorSampler.index;
    DestroyResourcesForTest(runtime, resources);
    EXPECT_TRUE(!resources.program.pipeline.IsValid());
    EXPECT_TRUE(!resources.program.pipelineLayout.IsValid());
    EXPECT_TRUE(!resources.input.bindGroup.IsValid());
    EXPECT_TRUE(!resources.program.sceneColorSampler.IsValid());
    EXPECT_TRUE(!resources.input.boundSceneColor.IsValid());
    EXPECT_TRUE(resources.program.outputFormat == Format::Undefined);
    EXPECT_TRUE(device.GetBindGroupFreed(bindGroupIndex));
    EXPECT_TRUE(device.GetSamplerDestroyed(samplerIndex));
}

TEST(Postprocess, DeviceLostDestroyResourcesOrFatalAbandonsTonemapResourcesWithoutToken) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    duct::postprocess::PostChain chain;
    auto configured = chain.Configure(duct::postprocess::PostChainConfig{
        .gpuRuntime = &runtime,
        .tonemapVertexShader =
            {
                .format = ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
        .tonemapFragmentShader =
            {
                .format = ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
    });
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto prepared = chain.Prepare(Format::R8G8B8A8_UNorm);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();

    const auto progressBefore = device.GetLastSubmittedGpuProgress();
    const auto shaderCount = device.GetShaderCount();
    const auto pipelineCount = device.GetPipelineCount();
    const auto bindGroupCount = device.GetAllocateBindGroupCount();
    const auto samplerCount = device.GetSamplerCreateCount();

    device.NotifyDeviceLost();
    chain.DestroyResourcesOrFatal();

    // Abandoned instead of retired: the tonemap records are dropped without a completed token and
    // without calling Destroy* on the lost device.
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    EXPECT_FALSE(chain.HasPreparedTonemap());
    for (std::size_t index = 1; index <= shaderCount; ++index) {
        EXPECT_FALSE(device.GetShaderDestroyed(static_cast<std::uint32_t>(index)));
    }
    for (std::size_t index = 1; index <= pipelineCount; ++index) {
        EXPECT_FALSE(device.GetPipelineDestroyed(static_cast<std::uint32_t>(index)));
    }
    for (std::size_t index = 1; index <= bindGroupCount; ++index) {
        EXPECT_FALSE(device.GetBindGroupFreed(static_cast<std::uint32_t>(index)));
    }
    for (std::size_t index = 1; index <= samplerCount; ++index) {
        EXPECT_FALSE(device.GetSamplerDestroyed(static_cast<std::uint32_t>(index)));
    }
}

TEST(Postprocess, DeviceLostCreateFailureDropsPartialTonemapRecordsWithoutToken) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    device.SetFailNextCreateSampler(true);
    const auto progressBefore = device.GetLastSubmittedGpuProgress();
    const auto shaderCountBefore = device.GetShaderCount();
    const auto bindGroupCountBefore = device.GetAllocateBindGroupCount();

    device.NotifyDeviceLost();
    auto created = CreateTonemapProgram(runtime, createDesc);

    // The failure cleanup abandons the partially created records: no completed token, no Destroy*.
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    for (std::size_t index = 1; index <= shaderCountBefore + 2U; ++index) {
        EXPECT_FALSE(device.GetShaderDestroyed(static_cast<std::uint32_t>(index)));
    }
    for (std::size_t index = 1; index <= bindGroupCountBefore + 1U; ++index) {
        EXPECT_FALSE(device.GetBindGroupFreed(static_cast<std::uint32_t>(index)));
    }
}

TEST(Postprocess, BindTonemapPassInputSkipsStableTextureUpdate) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);

    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsOk());
    auto program = createResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    const TextureHandle texture = CreateMockSampledTexture(device);

    auto firstBind = BindTonemapPassInput(runtime, resources.program, resources.input, texture);
    EXPECT_TRUE(firstBind.IsOk());
    EXPECT_TRUE(resources.input.boundSceneColor == texture);
    EXPECT_TRUE(device.GetUpdateBindGroupCount() == 1);

    auto secondBind = BindTonemapPassInput(runtime, resources.program, resources.input, texture);
    EXPECT_TRUE(secondBind.IsOk());
    EXPECT_TRUE(device.GetUpdateBindGroupCount() == 1);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, CreateResourcesRejectsUndefinedOutputFormat) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    TonemapPassCreateDesc createDesc;
    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == ErrorCode::InvalidData);
}

TEST(Postprocess, CreateResourcesRejectsMissingShaderBytecodeFormat) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    TonemapPassCreateDesc createDesc;
    createDesc.vertexShader.bytecode = shaderBytes;
    createDesc.fragmentShader.bytecode = shaderBytes;
    createDesc.outputFormat = Format::B8G8R8A8_SRGB;

    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == ErrorCode::InvalidData);
    EXPECT_NE(std::string(createResult.GetError().Message()).find("bytecode format"),
              std::string::npos);
}

TEST(Postprocess, CreateResourcesRejectsDxilForVulkanBackend) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestDxilBytes();
    TonemapPassCreateDesc createDesc;
    createDesc.vertexShader.format = ShaderBytecodeFormat::Dxil;
    createDesc.vertexShader.bytecode = shaderBytes;
    createDesc.fragmentShader.format = ShaderBytecodeFormat::Dxil;
    createDesc.fragmentShader.bytecode = shaderBytes;
    createDesc.outputFormat = Format::B8G8R8A8_SRGB;

    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == ErrorCode::InvalidData);
    EXPECT_NE(std::string(createResult.GetError().Message()).find("does not match RHI backend"),
              std::string::npos);
}

TEST(Postprocess, CreateResourcesRejectsSpirvForD3D12Backend) {
    MockDevice device;
    device.SetBackend(Backend::D3D12);
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);

    auto createResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == ErrorCode::InvalidData);
    EXPECT_NE(std::string(createResult.GetError().Message()).find("does not match RHI backend"),
              std::string::npos);
}

TEST(Postprocess, TonemapPassRendersToTextureTarget) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    PostprocessCommandList commandList;
    Graph graph;
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    auto resourceResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(resourceResult.IsOk());
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    auto desc = MakeDesc(CreateMockSampledTexture(device));
    desc.ldrOutput.texture = TextureHandle{77, 1};
    desc.ldrOutput.initialState = duct::rhi::ResourceState::Common;
    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, desc.hdrInput.texture);
    EXPECT_TRUE(bindResult.IsOk());

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    EXPECT_TRUE(addResult.IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList, {});
    EXPECT_TRUE(executeResult.IsOk());

    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.target.kind ==
                RenderingAttachmentTargetKind::Texture);
    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.target.texture ==
                TextureHandle(77, 1));
    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.finalState ==
                ResourceState::ShaderRead);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, TonemapPassPresentationPathUnchanged) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    PostprocessCommandList commandList;
    Graph graph;
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    auto resourceResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(resourceResult.IsOk());
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    auto desc = MakeDesc(CreateMockSampledTexture(device));
    DeclarePresentationOutput(graph, desc);
    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, desc.hdrInput.texture);
    EXPECT_TRUE(bindResult.IsOk());

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    EXPECT_TRUE(addResult.IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList, {});
    EXPECT_TRUE(executeResult.IsOk());

    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.target.kind ==
                RenderingAttachmentTargetKind::PresentationTarget);
    EXPECT_TRUE(commandList.lastRenderingInfo.colorAttachment.finalState == ResourceState::Present);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, TonemapPassRejectsImplicitPresentationImport) {
    Graph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();

    auto result = AddTonemapPass(graph, resources.program, resources.input, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(
        std::string(result.GetError().Message()).find("presentation ldrOutput must be imported"),
        std::string::npos);
}

// Rendering-scope cleanup: after BeginRendering succeeds, a mid-pass failure
// must still close the scope (call EndRendering) before propagating the error,
// or the command list is left in an open-pass state (Vulkan validation error /
// corrupt frame). The tonemap pass and the scene_color pass share the same
// failInPass helper, so covering tonemap here exercises that pattern; the
// scene_color pass needs a real RHI device and is covered by the (GPU-gated)
// scene renderer integration tests.
TEST(Postprocess, TonemapPassClosesRenderingScopeWhenSetPipelineFails) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    PostprocessCommandList commandList;
    Graph graph;
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    auto resourceResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(resourceResult.IsOk());
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    auto desc = MakeDesc(CreateMockSampledTexture(device));
    DeclarePresentationOutput(graph, desc);
    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, desc.hdrInput.texture);
    EXPECT_TRUE(bindResult.IsOk());

    commandList.failSetPipeline = true;

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    EXPECT_TRUE(addResult.IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList, {});

    // The forced SetPipeline failure must propagate out of Execute...
    EXPECT_TRUE(executeResult.IsErr());
    // ...but the rendering scope opened by BeginRendering must still be closed.
    EXPECT_TRUE(commandList.beginRenderingCount == 1);
    EXPECT_TRUE(commandList.endRenderingCount == 1);

    DestroyResourcesForTest(runtime, resources);
}

TEST(Postprocess, TonemapPassClosesRenderingScopeWhenDrawFails) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    PostprocessCommandList commandList;
    Graph graph;
    const auto shaderBytes = MakeTestSpirvBytes();
    const auto createDesc = MakeTonemapCreateDesc(shaderBytes);
    auto resourceResult = CreateTonemapProgram(runtime, createDesc);
    ASSERT_TRUE(resourceResult.IsOk());
    auto program = resourceResult.Unwrap();
    auto input = CreateTonemapInputBinding(runtime, program, "test_tonemap_input");
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    TonemapTestResources resources{program, input.Unwrap()};
    auto desc = MakeDesc(CreateMockSampledTexture(device));
    DeclarePresentationOutput(graph, desc);
    auto bindResult =
        BindTonemapPassInput(runtime, resources.program, resources.input, desc.hdrInput.texture);
    EXPECT_TRUE(bindResult.IsOk());

    // Fail at the last recorded command in the pass: every prior command
    // succeeded, so this proves the scope is closed even on a late failure.
    commandList.failDraw = true;

    auto addResult = AddTonemapPass(graph, resources.program, resources.input, desc);
    EXPECT_TRUE(addResult.IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList, {});

    EXPECT_TRUE(executeResult.IsErr());
    EXPECT_TRUE(commandList.beginRenderingCount == 1);
    EXPECT_TRUE(commandList.endRenderingCount == 1);

    DestroyResourcesForTest(runtime, resources);
}

[[nodiscard]] auto MakePostIdentity() -> duct::render::GraphBindingIdentity {
    return duct::render::GraphBindingIdentity{
        .frameSerial = duct::render::FrameSerial{.value = 3},
        .outputId = duct::render::OutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeSceneLinearBinding(const duct::frame_graph::Builder& builder,
                                          duct::frame_graph::ResourceHandle resource,
                                          std::uint32_t width, std::uint32_t height)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = MakePostIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = width, .height = height},
                .format = Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::SceneLinearHdr,
    };
}

[[nodiscard]] auto MakeDisplayBinding(const duct::frame_graph::Builder& builder,
                                      duct::frame_graph::ResourceHandle resource,
                                      std::uint32_t width, std::uint32_t height, Format format,
                                      duct::render::ColorDomain domain)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = MakePostIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = width, .height = height},
                .format = format,
                .sampleCount = 1,
            },
        .colorDomain = domain,
    };
}

TEST(Postprocess, PostChainRequiresTonemapBytecode) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    duct::postprocess::PostChain chain;
    auto configured = chain.Configure(duct::postprocess::PostChainConfig{
        .gpuRuntime = &runtime,
    });
    ASSERT_TRUE(configured.IsErr());
    EXPECT_NE(std::string(configured.GetError().Message()).find("tonemap shader bytecode"),
              std::string::npos);
}

TEST(Postprocess, PostChainCannotBuildWithoutPreparedTonemap) {
    Graph graph;
    auto& builder = graph.GetBuilder();
    auto scene = builder.CreateTexture(duct::frame_graph::TextureDesc{
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = Format::R16G16B16A16_SFloat,
        .debugName = "SceneColor",
    });
    ASSERT_TRUE(scene.IsOk()) << scene.GetError().Message();
    auto display = builder.ImportTexture(
        "ViewportColor", TextureHandle{77, 1},
        duct::frame_graph::TextureDesc{
            .width = 64,
            .height = 64,
            .format = Format::R8G8B8A8_UNorm,
            .initialState = duct::rhi::ResourceState::Common,
            .debugName = "ViewportColor",
            .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = duct::frame_graph::FrameOutputKind::Viewport,
            .outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame,
        });
    auto producer = builder.BeginPass(
        "scene_color", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
    ASSERT_TRUE(producer.IsOk()) << producer.GetError().Message();
    ASSERT_TRUE(
        builder
            .SetColorAttachment(scene.Unwrap(), duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    duct::postprocess::PostChain chain;
    auto built =
        chain.Build(graph, MakeSceneLinearBinding(graph.GetBuilder(), scene.Unwrap(), 64, 64),
                    MakeDisplayBinding(graph.GetBuilder(), display, 64, 64, Format::R8G8B8A8_UNorm,
                                       duct::render::ColorDomain::DisplayAcesUnorm));
    ASSERT_TRUE(built.IsErr());
    EXPECT_NE(std::string(built.GetError().Message()).find("prepared tonemap"), std::string::npos);
}

TEST(Postprocess, PostChainAddsTonemapOnceAndRejectsSceneLinearDisplay) {
    MockDevice device;
    auto runtimeResult = CreateTestGpuRuntime(device);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shaderBytes = MakeTestSpirvBytes();
    duct::postprocess::PostChain chain;
    auto configured = chain.Configure(duct::postprocess::PostChainConfig{
        .gpuRuntime = &runtime,
        .tonemapVertexShader =
            {
                .format = ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
        .tonemapFragmentShader =
            {
                .format = ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
    });
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto prepared = chain.Prepare(Format::R8G8B8A8_UNorm);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();

    EXPECT_EQ(device.GetAllocateBindGroupCount(), 0U)
        << "Preparing the program must not create a view input.";

    Graph wrongDomainGraph;
    auto& wrongBuilder = wrongDomainGraph.GetBuilder();
    auto wrongScene = wrongBuilder.CreateTexture(duct::frame_graph::TextureDesc{
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = Format::R16G16B16A16_SFloat,
        .debugName = "SceneColor",
    });
    ASSERT_TRUE(wrongScene.IsOk()) << wrongScene.GetError().Message();
    auto wrongDisplay = wrongBuilder.ImportTexture(
        "ViewportColor", TextureHandle{77, 1},
        duct::frame_graph::TextureDesc{
            .width = 64,
            .height = 64,
            .format = Format::R8G8B8A8_UNorm,
            .initialState = duct::rhi::ResourceState::Common,
            .debugName = "ViewportColor",
            .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = duct::frame_graph::FrameOutputKind::Viewport,
            .outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame,
        });
    auto wrongProducer = wrongBuilder.BeginPass(
        "scene_color", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
    ASSERT_TRUE(wrongProducer.IsOk()) << wrongProducer.GetError().Message();
    ASSERT_TRUE(wrongBuilder
                    .SetColorAttachment(wrongScene.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    auto displayAsScene =
        MakeDisplayBinding(wrongBuilder, wrongDisplay, 64, 64, Format::R8G8B8A8_UNorm,
                           duct::render::ColorDomain::SceneLinearHdr);
    auto rejected = chain.Build(wrongDomainGraph,
                                MakeSceneLinearBinding(wrongBuilder, wrongScene.Unwrap(), 64, 64),
                                displayAsScene);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(std::string(rejected.GetError().Message()).find("display color domain"),
              std::string::npos);

    Graph graph;
    auto& builder = graph.GetBuilder();
    auto scene = builder.CreateTexture(duct::frame_graph::TextureDesc{
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = Format::R16G16B16A16_SFloat,
        .debugName = "SceneColor",
    });
    ASSERT_TRUE(scene.IsOk()) << scene.GetError().Message();
    auto display = builder.ImportTexture(
        "ViewportColor", TextureHandle{77, 1},
        duct::frame_graph::TextureDesc{
            .width = 64,
            .height = 64,
            .format = Format::R8G8B8A8_UNorm,
            .initialState = duct::rhi::ResourceState::Common,
            .debugName = "ViewportColor",
            .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = duct::frame_graph::FrameOutputKind::Viewport,
            .outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame,
        });
    auto producer = builder.BeginPass(
        "scene_color", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
    ASSERT_TRUE(producer.IsOk()) << producer.GetError().Message();
    ASSERT_TRUE(
        builder
            .SetColorAttachment(scene.Unwrap(), duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    auto built =
        chain.Build(graph, MakeSceneLinearBinding(graph.GetBuilder(), scene.Unwrap(), 64, 64),
                    MakeDisplayBinding(graph.GetBuilder(), display, 64, 64, Format::R8G8B8A8_UNorm,
                                       duct::render::ColorDomain::DisplayAcesUnorm));
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_EQ(device.GetAllocateBindGroupCount(), 1U)
        << "The recorded view owns exactly its input binding.";
    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    std::size_t tonemapCount = 0;
    for (const auto& pass : plan.Unwrap().get().passes) {
        if (pass.name == "tonemap/editor.viewport") {
            ++tonemapCount;
        }
    }
    EXPECT_EQ(tonemapCount, 1U);
    chain.DestroyResourcesOrFatal();
}

} // namespace

TEST(Postprocess, BloomPyramidHalvesOddExtentsUntilEitherAxisWouldDropBelowTwo) {
    const duct::postprocess::BloomSettings settings{.enabled = true};
    const auto narrow = duct::postprocess::PlanBloomPyramid({123, 7}, settings);
    ASSERT_TRUE(narrow.IsOk());
    ASSERT_EQ(narrow.Unwrap().count, 1U);
    EXPECT_EQ(narrow.Unwrap().extents[0].width, 61U);
    EXPECT_EQ(narrow.Unwrap().extents[0].height, 3U);
    const auto hd = duct::postprocess::PlanBloomPyramid({1921, 1081}, settings);
    ASSERT_TRUE(hd.IsOk());
    ASSERT_EQ(hd.Unwrap().count, 6U);
    const std::array expected{duct::render::Extent2D{960, 540}, duct::render::Extent2D{480, 270},
                              duct::render::Extent2D{240, 135}, duct::render::Extent2D{120, 67},
                              duct::render::Extent2D{60, 33},   duct::render::Extent2D{30, 16}};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(hd.Unwrap().extents[i].width, expected[i].width);
        EXPECT_EQ(hd.Unwrap().extents[i].height, expected[i].height);
    }
}

TEST(Postprocess, BloomPyramidBypassesDisabledZeroIntensityAndSmallSource) {
    using duct::postprocess::PlanBloomPyramid;
    for (const auto& result :
         {PlanBloomPyramid({1920, 1080}, {}), PlanBloomPyramid({1, 1920}, {.enabled = true}),
          PlanBloomPyramid({1920, 1}, {.enabled = true}),
          PlanBloomPyramid({1920, 1080}, {.enabled = true, .intensity = 0.0F})}) {
        ASSERT_TRUE(result.IsOk());
        EXPECT_EQ(result.Unwrap().count, 0U);
    }
}

TEST(Postprocess, BloomPyramidRejectsInvalidEnabledSettings) {
    const auto result =
        duct::postprocess::PlanBloomPyramid({1920, 1080}, {.enabled = true, .softKnee = 1.2F});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(Postprocess, BloomSlotKeepsBindingsWhenRetirementIsRejected) {
    using namespace duct;
    MockDevice device;
    auto created = CreateTestGpuRuntime(device);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto runtime = std::move(created).Unwrap();
    const rhi::BindGroupLayoutEntry output{1, rhi::BindingType::StorageTexture,
                                           rhi::ShaderStageMask::Compute};
    const auto layout = device.CreateBindGroupLayout({.bindings = {&output, 1}});
    ASSERT_TRUE(layout.IsOk()) << FormatError(layout.GetError());
    const auto group = runtime.AllocateBindGroup(
        {.layout = layout.Unwrap(), .kind = gpu_runtime::DescriptorKind::StorageTexture});
    ASSERT_TRUE(group.IsOk()) << FormatError(group.GetError());
    postprocess::BloomFrameSlot slot;
    slot.bindings.front().group = group.Unwrap();
    postprocess::BloomPass bloom;

    const auto rejected = bloom.Retire(runtime, slot, {});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(slot.bindings.front().group, group.Unwrap());
    const auto completed =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "Bloom retire test");
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto retired = bloom.Retire(runtime, slot, completed.Unwrap());
    ASSERT_TRUE(retired.IsOk()) << FormatError(retired.GetError());
    EXPECT_FALSE(slot.bindings.front().group.IsValid());
    runtime.CollectRetired();
    EXPECT_TRUE(device.GetBindGroupFreed(group.Unwrap().index));
    device.DestroyBindGroupLayout(layout.Unwrap());
}

static_assert(!std::is_copy_constructible_v<duct::postprocess::PostChain>);
static_assert(!std::is_copy_assignable_v<duct::postprocess::PostChain>);
static_assert(!std::is_move_constructible_v<duct::postprocess::PostChain>);
static_assert(!std::is_move_assignable_v<duct::postprocess::PostChain>);
