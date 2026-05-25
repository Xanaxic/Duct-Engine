#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <span>

namespace {

using duct::ErrorCode;
using duct::frame_graph::FrameGraph;
using duct::frame_graph::kInvalidResourceHandle;
using duct::postprocess::AddTonemapPass;
using duct::postprocess::BindTonemapPassInput;
using duct::postprocess::CreateTonemapPassResources;
using duct::postprocess::DestroyTonemapPassResources;
using duct::postprocess::PostProcessImage;
using duct::postprocess::TonemapPassCreateDesc;
using duct::postprocess::TonemapPassDesc;
using duct::postprocess::TonemapPassResources;
using duct::rhi::DescriptorSetHandle;
using duct::rhi::Format;
using duct::rhi::PipelineHandle;
using duct::rhi::RHICommandList;
using duct::rhi::RenderingInfo;
using duct::rhi::SamplerHandle;
using duct::rhi::ShaderStageMask;
using duct::rhi::TextureHandle;
using duct::tests::rendering::MockDevice;

class RecordingCommandList final : public RHICommandList {
  public:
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

    auto SetPipeline(PipelineHandle pipeline) -> duct::Result<void> override {
        lastPipeline = pipeline;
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

    auto SetVertexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto SetIndexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto BindDescriptorSet(std::uint32_t setIndex, PipelineHandle pipelineLayout,
                           DescriptorSetHandle set) -> duct::Result<void> override {
        lastDescriptorSetIndex = setIndex;
        lastPipelineLayout = pipelineLayout;
        lastDescriptorSet = set;
        return duct::Result<void>::Ok();
    }

    auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
              std::uint32_t firstInstance) -> duct::Result<void> override {
        lastVertexCount = vertexCount;
        lastInstanceCount = instanceCount;
        lastFirstVertex = firstVertex;
        lastFirstInstance = firstInstance;
        return duct::Result<void>::Ok();
    }

    auto DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t,
                     std::uint32_t) -> duct::Result<void> override {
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
    RenderingInfo lastRenderingInfo{};
    PipelineHandle lastPipeline{};
    PipelineHandle lastPipelineLayout{};
    PipelineHandle lastPushPipelineLayout{};
    DescriptorSetHandle lastDescriptorSet{};
    std::uint32_t lastDescriptorSetIndex = 0;
    ShaderStageMask lastPushStages = ShaderStageMask::None;
    std::uint32_t lastPushOffset = 0;
    std::size_t lastPushSize = 0;
    std::uint32_t lastVertexCount = 0;
    std::uint32_t lastInstanceCount = 0;
    std::uint32_t lastFirstVertex = 0;
    std::uint32_t lastFirstInstance = 0;
};

[[nodiscard]] auto MakeResources(Format outputFormat = Format::B8G8R8A8_SRGB,
                                 TextureHandle boundSceneColor = TextureHandle{1, 1})
    -> TonemapPassResources {
    TonemapPassResources resources;
    resources.vertexShader = duct::rhi::ShaderHandle{1, 1};
    resources.fragmentShader = duct::rhi::ShaderHandle{2, 1};
    resources.descriptorLayout = duct::rhi::DescriptorLayoutHandle{3, 1};
    resources.descriptorSet = DescriptorSetHandle{4, 1};
    resources.sceneColorSampler = SamplerHandle{5, 1};
    resources.boundSceneColor = boundSceneColor;
    resources.pipelineLayout = PipelineHandle{6, 1};
    resources.pipeline = PipelineHandle{7, 1};
    resources.outputFormat = outputFormat;
    return resources;
}

[[nodiscard]] auto MakeDesc(TextureHandle texture = TextureHandle{1, 1},
                            Format outputFormat = Format::B8G8R8A8_SRGB) -> TonemapPassDesc {
    TonemapPassDesc desc;
    desc.hdrInput = PostProcessImage{
        .texture = texture,
        .resource = 1,
        .width = 1920,
        .height = 1080,
        .format = Format::R16G16B16A16_SFloat,
    };
    desc.ldrOutput = PostProcessImage{
        .resource = 2,
        .width = 1920,
        .height = 1080,
        .format = outputFormat,
    };
    desc.exposure = 1.0F;
    return desc;
}

void TestValidDescAddsPass() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsOk());
    auto output = result.Unwrap();
    assert(output.resource == desc.ldrOutput.resource);
    assert(output.width == desc.ldrOutput.width);
    assert(output.height == desc.ldrOutput.height);
    assert(output.format == desc.ldrOutput.format);
    assert(graph.Compile().IsOk());
}

void TestTonemapPassExecutesGraphicsCommands() {
    MockDevice device;
    RecordingCommandList commandList;
    FrameGraph graph;
    const std::array<std::byte, 4> shaderBytes{};
    TonemapPassCreateDesc createDesc;
    createDesc.vertexShaderSpirv = shaderBytes;
    createDesc.fragmentShaderSpirv = shaderBytes;
    createDesc.outputFormat = Format::B8G8R8A8_SRGB;
    auto resourceResult = CreateTonemapPassResources(device, createDesc);
    assert(resourceResult.IsOk());
    auto resources = resourceResult.Unwrap();
    auto desc = MakeDesc();
    desc.exposure = 0.5F;
    auto bindResult = BindTonemapPassInput(device, resources, desc.hdrInput.texture);
    assert(bindResult.IsOk());

    auto addResult = AddTonemapPass(graph, resources, desc);
    assert(addResult.IsOk());
    assert(graph.Compile().IsOk());
    auto executeResult = graph.Execute(device, commandList);
    assert(executeResult.IsOk());

    assert(device.GetUpdateDescCount() == 1);
    const auto& writes = device.GetDescSetWrites(resources.descriptorSet);
    assert(writes.size() == 1);
    assert(writes[0].image.texture == desc.hdrInput.texture);
    assert(writes[0].image.sampler == resources.sceneColorSampler);
    assert(commandList.beginRenderingCount == 1);
    assert(commandList.endRenderingCount == 1);
    assert(commandList.lastRenderingInfo.colorAttachment.format == desc.ldrOutput.format);
    assert(commandList.lastRenderingInfo.renderWidth == desc.ldrOutput.width);
    assert(commandList.lastRenderingInfo.renderHeight == desc.ldrOutput.height);
    assert(commandList.lastPipeline == resources.pipeline);
    assert(commandList.viewportCount == 1);
    assert(commandList.scissorCount == 1);
    assert(commandList.lastDescriptorSet == resources.descriptorSet);
    assert(commandList.lastDescriptorSetIndex == 0);
    assert(commandList.lastPushPipelineLayout == resources.pipelineLayout);
    assert(commandList.lastPushStages == ShaderStageMask::Fragment);
    assert(commandList.lastPushOffset == 0);
    assert(commandList.lastPushSize == sizeof(float));
    assert(commandList.lastVertexCount == 3);
    assert(commandList.lastInstanceCount == 1);

    DestroyTonemapPassResources(device, resources);
}

void TestInvalidHdrTextureFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc(TextureHandle{});

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestInvalidResourcesFail() {
    FrameGraph graph;
    TonemapPassResources resources;
    auto desc = MakeDesc();

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestUnboundInputFails() {
    FrameGraph graph;
    auto resources = MakeResources(Format::B8G8R8A8_SRGB, TextureHandle{});
    auto desc = MakeDesc();

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestOutputFormatMismatchFails() {
    FrameGraph graph;
    auto resources = MakeResources(Format::R8G8B8A8_UNorm);
    auto desc = MakeDesc(TextureHandle{1, 1}, Format::B8G8R8A8_SRGB);

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroHdrInputWidthFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.width = 0;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroHdrInputHeightFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.height = 0;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroLdrOutputWidthFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.width = 0;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroLdrOutputHeightFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.height = 0;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestMismatchedDimensionsFail() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.width = 1280;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestUndefinedHdrInputFormatFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.hdrInput.format = Format::Undefined;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestUndefinedLdrOutputFormatFails() {
    FrameGraph graph;
    auto resources = MakeResources();
    auto desc = MakeDesc();
    desc.ldrOutput.format = Format::Undefined;

    auto result = AddTonemapPass(graph, resources, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestPostProcessImageDefaults() {
    PostProcessImage img;
    assert(!img.texture.IsValid());
    assert(img.resource == kInvalidResourceHandle);
    assert(img.width == 0);
    assert(img.height == 0);
    assert(img.format == Format::Undefined);
}

void TestPostProcessImageExplicitInit() {
    PostProcessImage img{
        .texture = TextureHandle{42, 7},
        .resource = 99,
        .width = 1920,
        .height = 1080,
        .format = Format::B8G8R8A8_SRGB,
    };
    assert(img.texture == TextureHandle(42, 7));
    assert(img.resource == 99);
    assert(img.width == 1920);
    assert(img.height == 1080);
    assert(img.format == Format::B8G8R8A8_SRGB);
}

void TestTonemapPassDescDefaults() {
    TonemapPassDesc desc;
    assert(!desc.hdrInput.texture.IsValid());
    assert(desc.hdrInput.resource == kInvalidResourceHandle);
    assert(desc.ldrOutput.resource == kInvalidResourceHandle);
    assert(desc.exposure == 1.0F);
}

void TestCreateAndDestroyResources() {
    MockDevice device;
    const std::array<std::byte, 4> shaderBytes{};
    TonemapPassCreateDesc createDesc;
    createDesc.vertexShaderSpirv = shaderBytes;
    createDesc.fragmentShaderSpirv = shaderBytes;
    createDesc.outputFormat = Format::B8G8R8A8_SRGB;

    auto createResult = CreateTonemapPassResources(device, createDesc);
    assert(createResult.IsOk());
    auto resources = createResult.Unwrap();
    assert(resources.pipeline.IsValid());
    assert(resources.pipelineLayout.IsValid());
    assert(resources.descriptorSet.IsValid());
    assert(resources.sceneColorSampler.IsValid());
    assert(!resources.boundSceneColor.IsValid());
    assert(resources.outputFormat == Format::B8G8R8A8_SRGB);
    assert(device.GetAllocDescSetCount() == 1);
    assert(device.GetSamplerCreateCount() == 1);

    const auto descriptorSetIndex = resources.descriptorSet.index;
    const auto samplerIndex = resources.sceneColorSampler.index;
    DestroyTonemapPassResources(device, resources);
    assert(!resources.pipeline.IsValid());
    assert(!resources.pipelineLayout.IsValid());
    assert(!resources.descriptorSet.IsValid());
    assert(!resources.sceneColorSampler.IsValid());
    assert(!resources.boundSceneColor.IsValid());
    assert(resources.outputFormat == Format::Undefined);
    assert(device.GetDescSetFreed(descriptorSetIndex));
    assert(device.GetSamplerDestroyed(samplerIndex));
}

void TestBindTonemapPassInputSkipsStableTextureUpdate() {
    MockDevice device;
    const std::array<std::byte, 4> shaderBytes{};
    TonemapPassCreateDesc createDesc;
    createDesc.vertexShaderSpirv = shaderBytes;
    createDesc.fragmentShaderSpirv = shaderBytes;
    createDesc.outputFormat = Format::B8G8R8A8_SRGB;

    auto createResult = CreateTonemapPassResources(device, createDesc);
    assert(createResult.IsOk());
    auto resources = createResult.Unwrap();
    const TextureHandle texture{9, 1};

    auto firstBind = BindTonemapPassInput(device, resources, texture);
    assert(firstBind.IsOk());
    assert(resources.boundSceneColor == texture);
    assert(device.GetUpdateDescCount() == 1);

    auto secondBind = BindTonemapPassInput(device, resources, texture);
    assert(secondBind.IsOk());
    assert(device.GetUpdateDescCount() == 1);

    DestroyTonemapPassResources(device, resources);
}

void TestCreateResourcesRejectsUndefinedOutputFormat() {
    MockDevice device;
    TonemapPassCreateDesc createDesc;
    auto createResult = CreateTonemapPassResources(device, createDesc);
    assert(createResult.IsErr());
    assert(createResult.GetError() == ErrorCode::InvalidData);
}

} // namespace

int main() {
    TestValidDescAddsPass();
    TestTonemapPassExecutesGraphicsCommands();
    TestInvalidHdrTextureFails();
    TestInvalidResourcesFail();
    TestUnboundInputFails();
    TestOutputFormatMismatchFails();
    TestZeroHdrInputWidthFails();
    TestZeroHdrInputHeightFails();
    TestZeroLdrOutputWidthFails();
    TestZeroLdrOutputHeightFails();
    TestMismatchedDimensionsFail();
    TestUndefinedHdrInputFormatFails();
    TestUndefinedLdrOutputFormatFails();
    TestPostProcessImageDefaults();
    TestPostProcessImageExplicitInit();
    TestTonemapPassDescDefaults();
    TestCreateAndDestroyResources();
    TestBindTonemapPassInputSkipsStableTextureUpdate();
    TestCreateResourcesRejectsUndefinedOutputFormat();
    return 0;
}
