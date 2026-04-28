#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>

namespace {

// ── ShaderModuleDesc tests ──────────────────────────────────────────

void TestShaderModuleDescDefaults() {
    const duct::rhi::ShaderModuleDesc desc;
    assert(desc.stage == duct::rhi::ShaderStage::Vertex);
    assert(desc.spirv.empty());
    assert(desc.debugName == nullptr);
}

void TestShaderModuleDescCustomStage() {
    duct::rhi::ShaderModuleDesc desc;
    desc.stage = duct::rhi::ShaderStage::Fragment;
    assert(desc.stage == duct::rhi::ShaderStage::Fragment);
}

void TestValidateSpirvEmpty() {
    duct::rhi::ShaderModuleDesc desc;
    desc.spirv = {};
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestValidateSpirvNot4ByteAligned() {
    std::byte data[5]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.spirv = std::span<const std::byte>(data, 5);
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestValidateSpirvTooSmall() {
    std::byte data[3]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.spirv = std::span<const std::byte>(data, 3);
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestValidateSpirvBadMagic() {
    std::byte data[12]{};
    duct::rhi::ShaderModuleDesc desc;
    desc.spirv = std::span<const std::byte>(data, 12);
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestValidateSpirvValidMagic() {
    // Valid SPIR-V magic: 0x07230203
    std::byte data[4];
    const std::uint32_t magic = 0x07230203;
    std::memcpy(data, &magic, sizeof(magic));
    duct::rhi::ShaderModuleDesc desc;
    desc.spirv = std::span<const std::byte>(data, 4);
    auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

// ── VertexBufferLayoutDesc tests ────────────────────────────────────

void TestVertexBufferLayoutDefaultInvalid() {
    duct::rhi::VertexBufferLayoutDesc desc;
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr()); // stride == 0
}

void TestVertexBufferLayoutValid() {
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
    assert(result.IsOk());
}

void TestVertexBufferLayoutAttributeUndefinedFormat() {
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
    assert(result.IsErr());
}

void TestVertexBufferLayoutOffsetExceedsStride() {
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
    assert(result.IsErr());
}

void TestVertexBufferLayoutAttributeExtendsPastStride() {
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
    assert(result.IsErr());
}

void TestVertexBufferLayoutDuplicateLocation() {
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
    assert(result.IsErr());
}

// Triangle vertex layout: binding 0, stride 24, location 0 Float32x3, location 1 Float32x3
void TestTriangleVertexLayout() {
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
    assert(result.IsOk());
}

// ── GraphicsPipelineDesc tests ──────────────────────────────────────

void TestGraphicsPipelineDescDefaultsInvalid() {
    duct::rhi::GraphicsPipelineDesc desc;
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr()); // invalid shader/pipeline handles
}

void TestGraphicsPipelineDescValid() {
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
    assert(result.IsOk());
}

void TestGraphicsPipelineDescInvalidShader() {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::B8G8R8A8_UNorm,
    };
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestGraphicsPipelineDescUndefinedFormat() {
    duct::rhi::GraphicsPipelineDesc desc{
        .vertexShader = duct::rhi::ShaderHandle(0, 0),
        .fragmentShader = duct::rhi::ShaderHandle(1, 0),
        .pipelineLayout = duct::rhi::PipelineHandle(0, 0),
        .colorAttachmentFormat = duct::rhi::Format::Undefined,
    };
    auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
}

void TestGraphicsPipelineDescDefaultTopology() {
    duct::rhi::GraphicsPipelineDesc desc;
    assert(desc.topology == duct::rhi::PrimitiveTopology::TriangleList);
}

void TestPipelineLayoutDescDefaults() {
    duct::rhi::PipelineLayoutDesc desc;
    assert(desc.debugName == nullptr);
}

} // namespace

int main() {
    TestShaderModuleDescDefaults();
    TestShaderModuleDescCustomStage();
    TestValidateSpirvEmpty();
    TestValidateSpirvNot4ByteAligned();
    TestValidateSpirvTooSmall();
    TestValidateSpirvBadMagic();
    TestValidateSpirvValidMagic();
    TestVertexBufferLayoutDefaultInvalid();
    TestVertexBufferLayoutValid();
    TestVertexBufferLayoutAttributeUndefinedFormat();
    TestVertexBufferLayoutOffsetExceedsStride();
    TestVertexBufferLayoutAttributeExtendsPastStride();
    TestVertexBufferLayoutDuplicateLocation();
    TestTriangleVertexLayout();
    TestGraphicsPipelineDescDefaultsInvalid();
    TestGraphicsPipelineDescValid();
    TestGraphicsPipelineDescInvalidShader();
    TestGraphicsPipelineDescUndefinedFormat();
    TestGraphicsPipelineDescDefaultTopology();
    TestPipelineLayoutDescDefaults();
    return 0;
}
