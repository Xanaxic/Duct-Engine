#pragma once

#include "rhi_handles.h"
#include "rhi_shader.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi {

struct PipelineLayoutDesc {
    std::span<const DescriptorLayoutHandle> descriptorLayouts{};
    const char* debugName = nullptr;
};

struct VertexAttributeDesc {
    std::uint32_t location = 0;
    VertexFormat format = VertexFormat::Undefined;
    std::uint32_t offset = 0;
};

struct VertexBufferLayoutDesc {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    std::span<const VertexAttributeDesc> attributes{};
};

struct GraphicsPipelineDesc {
    ShaderHandle vertexShader{};
    ShaderHandle fragmentShader{};
    PipelineHandle pipelineLayout{};
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers{};
    const char* debugName = nullptr;
};

[[nodiscard]] constexpr auto VertexFormatByteSize(VertexFormat format) noexcept -> std::uint32_t {
    switch (format) {
    case VertexFormat::Float32:
        return 4;
    case VertexFormat::Float32x2:
        return 8;
    case VertexFormat::Float32x3:
        return 12;
    case VertexFormat::Float32x4:
        return 16;
    case VertexFormat::Undefined:
        break;
    }
    return 0;
}

// Validate vertex buffer layout: stride > 0, attributes have valid format, offsets within stride,
// locations not duplicated.
[[nodiscard]] inline auto Validate(const VertexBufferLayoutDesc& desc) -> Result<void> {
    if (desc.stride == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VertexBufferLayoutDesc: stride must be > 0");
    }
    for (const auto& attr : desc.attributes) {
        if (attr.format == VertexFormat::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "VertexBufferLayoutDesc: attribute format must not be Undefined");
        }
        if (attr.offset >= desc.stride) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "VertexBufferLayoutDesc: attribute offset >= stride");
        }
        const auto byteSize = VertexFormatByteSize(attr.format);
        if (byteSize > desc.stride - attr.offset) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "VertexBufferLayoutDesc: attribute extends past stride");
        }
    }
    // Check for duplicate locations
    for (std::size_t i = 0; i < desc.attributes.size(); ++i) {
        for (std::size_t j = i + 1; j < desc.attributes.size(); ++j) {
            if (desc.attributes[i].location == desc.attributes[j].location) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "VertexBufferLayoutDesc: duplicate attribute location");
            }
        }
    }
    return Result<void>::Ok();
}

// Validate graphics pipeline descriptor.
[[nodiscard]] inline auto Validate(const GraphicsPipelineDesc& desc) -> Result<void> {
    if (!desc.vertexShader.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: vertexShader handle is invalid");
    }
    if (!desc.fragmentShader.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: fragmentShader handle is invalid");
    }
    if (!desc.pipelineLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: pipelineLayout handle is invalid");
    }
    if (desc.colorAttachmentFormat == Format::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "GraphicsPipelineDesc: colorAttachmentFormat must not be Undefined");
    }
    for (const auto& vb : desc.vertexBuffers) {
        auto vbResult = Validate(vb);
        if (vbResult.IsErr())
            return vbResult;
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
