#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <cstddef>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string_view>

namespace {

TEST(RhiShaderPipeline, RasterizationDefaultsPreserveUnculledCounterClockwiseFaces) {
    const duct::rhi::GraphicsPipelineDesc desc;
    EXPECT_EQ(desc.cullMode, duct::rhi::CullMode::None);
    EXPECT_EQ(desc.frontFace, duct::rhi::FrontFace::CounterClockwise);
}

// ── ShaderModuleDesc tests ──────────────────────────────────────────

TEST(RhiShaderPipeline, ShaderModuleDescDefaults) {
    const duct::rhi::ShaderModuleDesc desc;
    EXPECT_TRUE(desc.format == duct::rhi::ShaderBytecodeFormat::Undefined);
    EXPECT_TRUE(desc.stage == duct::rhi::ShaderStage::Vertex);
    EXPECT_TRUE(desc.bytecode.empty());
    EXPECT_STREQ(desc.entryPoint, "main");
    EXPECT_TRUE(desc.debugName == nullptr);
}

TEST(RhiShaderPipeline, ShaderModuleDescCustomStage) {
    duct::rhi::ShaderModuleDesc desc;
    desc.stage = duct::rhi::ShaderStage::Fragment;
    EXPECT_TRUE(desc.stage == duct::rhi::ShaderStage::Fragment);
}

TEST(RhiShaderPipeline, ValidateSpirvEmpty) {
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.bytecode = {};
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, ValidateUndefinedFormatFails) {
    const std::byte data[4]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.bytecode = std::span<const std::byte>(data, 4);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, ValidateSpirvNot4ByteAligned) {
    std::byte data[5]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.bytecode = std::span<const std::byte>(data, 5);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, ValidateSpirvTooSmall) {
    std::byte data[3]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.bytecode = std::span<const std::byte>(data, 3);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, ValidateSpirvBadMagic) {
    std::byte data[12]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.bytecode = std::span<const std::byte>(data, 12);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, ValidateSpirvValidMagic) {
    // Valid SPIR-V magic: 0x07230203
    std::byte data[4];
    const std::uint32_t magic = 0x07230203;
    std::memcpy(data, &magic, sizeof(magic));
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.bytecode = std::span<const std::byte>(data, 4);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiShaderPipeline, ValidateDxilAcceptsBackendNeutralBytecode) {
    const std::byte data[4]{std::byte{0x44}, std::byte{0x58}, std::byte{0x42}, std::byte{0x43}};
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Dxil;
    desc.bytecode = std::span<const std::byte>(data, 4);
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

// ── VertexBufferLayoutDesc tests ────────────────────────────────────

TEST(RhiShaderPipeline, VertexBufferLayoutDefaultInvalid) {
    duct::rhi::VertexBufferLayoutDesc desc;
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr()); // stride == 0
}

TEST(RhiShaderPipeline, VertexBufferLayoutValid) {
    duct::rhi::VertexAttributeDesc attr{
        .location = 0,
        .format = duct::rhi::VertexFormat::Float32x3,
        .offset = 0,
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 12,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(&attr, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiShaderPipeline, VertexBufferLayoutAttributeUndefinedFormat) {
    duct::rhi::VertexAttributeDesc attr{
        .location = 0,
        .format = duct::rhi::VertexFormat::Undefined,
        .offset = 0,
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 12,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(&attr, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, VertexBufferLayoutOffsetExceedsStride) {
    duct::rhi::VertexAttributeDesc attr{
        .location = 0,
        .format = duct::rhi::VertexFormat::Float32x3,
        .offset = 12, // equal to stride -> should fail
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 12,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(&attr, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, VertexBufferLayoutAttributeExtendsPastStride) {
    duct::rhi::VertexAttributeDesc attr{
        .location = 0,
        .format = duct::rhi::VertexFormat::Float32x4,
        .offset = 12,
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 16,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(&attr, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, VertexBufferLayoutDuplicateLocation) {
    duct::rhi::VertexAttributeDesc attrs[2]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 24,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs, 2),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

// Triangle vertex layout: binding 0, stride 24, location 0 Float32x3, location 1 Float32x3
TEST(RhiShaderPipeline, TriangleVertexLayout) {
    duct::rhi::VertexAttributeDesc attrs[2]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
    };
    duct::rhi::VertexBufferLayoutDesc desc{
        .binding = 0,
        .stride = 24,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs, 2),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

// ── GraphicsPipelineDesc tests ──────────────────────────────────────

TEST(RhiShaderPipeline, GraphicsPipelineDescDefaultsInvalid) {
    duct::rhi::GraphicsPipelineDesc desc;
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr()); // invalid shader/pipeline handles
}

TEST(RhiShaderPipeline, GraphicsPipelineDescValid) {
    duct::rhi::VertexAttributeDesc attrs[2]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
    };
    duct::rhi::VertexBufferLayoutDesc vb{
        .binding = 0,
        .stride = 24,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs, 2),
    };
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
        .topology = duct::rhi::PrimitiveTopology::TriangleList,
        .vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(&vb, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiShaderPipeline, GraphicsPipelineDescInvalidShader) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, GraphicsPipelineDescUndefinedFormat) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::Undefined,
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhiShaderPipeline, DepthOnlyOpaquePipelineDoesNotRequireFragmentShader) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthAttachmentFormat = duct::rhi::Format::D32_SFloat},
    };
    EXPECT_TRUE(duct::rhi::Validate(desc).IsOk());
}

TEST(RhiShaderPipeline, DepthOnlyMaskPipelineAcceptsFragmentShader) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthAttachmentFormat = duct::rhi::Format::D32_SFloat},
    };
    EXPECT_TRUE(duct::rhi::Validate(desc).IsOk());
}

TEST(RhiShaderPipeline, ColorPipelineStillRequiresFragmentShader) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
    };
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiShaderPipeline, GraphicsPipelineDescDepthFormatAsColorFails) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::D32_SFloat,
    };
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiShaderPipeline, GraphicsPipelineDescDefaultTopology) {
    duct::rhi::GraphicsPipelineDesc desc;
    EXPECT_TRUE(desc.topology == duct::rhi::PrimitiveTopology::TriangleList);
}

TEST(RhiShaderPipeline, GraphicsPipelineDescRejectsInvalidFillMode) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .fillMode = static_cast<duct::rhi::FillMode>(255),
    };
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("fillMode"), std::string_view::npos);
}

TEST(RhiShaderPipeline, GraphicsPipelineSupportRequiresEnabledWireframeCapability) {
    using namespace duct::rhi;
    const FeatureProfile unsupported;
    EXPECT_FALSE(unsupported.supportsWireframeFill);
    GraphicsPipelineDesc desc;
    EXPECT_EQ(desc.fillMode, FillMode::Solid);
    EXPECT_TRUE(ValidateGraphicsPipelineSupport(desc, unsupported).IsOk());

    desc.fillMode = FillMode::Wireframe;
    auto rejected = ValidateGraphicsPipelineSupport(desc, unsupported);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(rejected.GetError().Message().find("fillModeNonSolid"), std::string_view::npos);
    EXPECT_TRUE(ValidateGraphicsPipelineSupport(desc, FeatureProfile{.supportsWireframeFill = true})
                    .IsOk());
}

TEST(RhiShaderPipeline, PipelineLayoutDescDefaults) {
    duct::rhi::PipelineLayoutDesc desc;
    EXPECT_TRUE(desc.debugName == nullptr);
}

TEST(RhiShaderPipeline, PipelineLayoutAllowsBackendDependentPushConstantLimit) {
    const duct::rhi::PushConstantRange range{
        .stages = duct::rhi::ShaderStageMask::Vertex,
        .offset = 0,
        .size = 256,
    };
    const duct::rhi::PipelineLayoutDesc desc{
        .pushConstantRanges = std::span<const duct::rhi::PushConstantRange>(&range, 1),
    };
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

// ── DepthStencilState / GraphicsPipelineDesc depth tests ────────────

TEST(RhiShaderPipeline, DepthStencilStateDefaults) {
    const duct::rhi::DepthStencilState ds;
    EXPECT_TRUE(!ds.depthTestEnable);
    EXPECT_TRUE(!ds.depthWriteEnable);
    EXPECT_TRUE(ds.depthCompareOp == duct::rhi::CompareOp::Less);
    EXPECT_TRUE(ds.depthAttachmentFormat == duct::rhi::Format::Undefined);
}

TEST(RhiShaderPipeline, GraphicsPipelineDescDefaultDepthOff) {
    // Default desc has depth off; depthAttachmentFormat is Undefined.
    const duct::rhi::GraphicsPipelineDesc desc;
    EXPECT_TRUE(!desc.depthStencil.depthTestEnable);
    EXPECT_TRUE(!desc.depthStencil.depthWriteEnable);
    EXPECT_TRUE(desc.depthStencil.depthAttachmentFormat == duct::rhi::Format::Undefined);
}

TEST(RhiShaderPipeline, DepthTestEnabledWithUndefinedFormatFails) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    desc.depthStencil.depthTestEnable = true;
    // depthAttachmentFormat stays Undefined
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiShaderPipeline, DepthTestEnabledWithColorFormatFails) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    desc.depthStencil.depthTestEnable = true;
    desc.depthStencil.depthAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm;
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiShaderPipeline, DepthWriteEnabledWithUndefinedFormatFails) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    desc.depthStencil.depthWriteEnable = true;
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiShaderPipeline, DepthTestAndWriteWithD32SFloatIsValid) {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::R16G16B16A16_SFloat,
    };
    desc.depthStencil.depthTestEnable = true;
    desc.depthStencil.depthWriteEnable = true;
    desc.depthStencil.depthCompareOp = duct::rhi::CompareOp::Less;
    desc.depthStencil.depthAttachmentFormat = duct::rhi::Format::D32_SFloat;
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiShaderPipeline, DepthAttachmentFormatColorFormatFails) {
    // depthAttachmentFormat set to a color format (not Undefined, not depth) must fail.
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    desc.depthStencil.depthAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm;
    auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

} // namespace

TEST(RhiShaderPipeline, CompressedFormatsCannotBeRenderTargets) {
    using namespace duct::rhi;
    for (auto format :
         {Format::BC1_UNorm, Format::BC1_SRGB, Format::BC3_UNorm, Format::BC3_SRGB,
          Format::BC5_UNorm, Format::BC7_UNorm, Format::BC7_SRGB, Format::BC6H_UFloat}) {
        GraphicsPipelineDesc pipeline{.vertexShader = ShaderHandle(0, 0),
                                      .fragmentShader = ShaderHandle(1, 0),
                                      .pipelineLayout = PipelineHandle(0, 0),
                                      .colorAttachmentFormat = format};
        EXPECT_TRUE(Validate(pipeline).IsErr()) << FormatName(format);
        TextureDesc texture{
            .width = 4, .height = 4, .format = format, .usage = TextureUsage::ColorAttachment};
        EXPECT_TRUE(Validate(texture).IsErr()) << FormatName(format);
        texture.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        EXPECT_TRUE(Validate(texture).IsOk()) << FormatName(format);
        texture.width = 3;
        EXPECT_TRUE(Validate(texture).IsErr()) << FormatName(format);
    }
}
