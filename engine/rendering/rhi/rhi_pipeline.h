#pragma once

#include "rhi_bind_group.h"
#include "rhi_handles.h"
#include "rhi_shader.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace duct::rhi {

namespace detail {
// A prewarm miss returns a successful null handle; it never creates a demand fallback.
enum class PipelineCreationMode : std::uint8_t { Demand, PrewarmIfSeen };
} // namespace detail

struct PushConstantRange {
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct PipelineLayoutDesc {
    std::span<const BindGroupLayoutHandle> bindGroupLayouts{};
    std::span<const PushConstantRange> pushConstantRanges{};
    const char* debugName = nullptr;
};

struct ComputePipelineDesc {
    ShaderHandle computeShader{};
    PipelineHandle pipelineLayout{};
    const char* debugName = nullptr;
    detail::PipelineCreationMode creationMode = detail::PipelineCreationMode::Demand;
};

[[nodiscard]] inline auto Validate(const ComputePipelineDesc& desc) -> Result<void> {
    if (!desc.computeShader.IsValid() || !desc.pipelineLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComputePipelineDesc: shader and layout handles must be valid",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

struct VertexAttributeDesc {
    std::uint32_t location = 0;
    VertexFormat format = VertexFormat::Undefined;
    std::uint32_t offset = 0;
    const char* semanticName = nullptr;
    std::uint32_t semanticIndex = 0;
};

enum class VertexStepMode : std::uint8_t { PerVertex, PerInstance };

// Guaranteed by Vulkan and D3D12; the two backends share this portable IA contract.
inline constexpr std::uint32_t kVertexBufferSlots = 16;
using VertexBufferStrides = std::array<std::uint32_t, kVertexBufferSlots>;

struct VertexBufferLayoutDesc {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    std::span<const VertexAttributeDesc> attributes{};
    VertexStepMode stepMode = VertexStepMode::PerVertex;
};

struct DepthStencilState {
    bool depthTestEnable = false;
    bool depthWriteEnable = false;
    CompareOp depthCompareOp = CompareOp::Less;
    Format depthAttachmentFormat = Format::Undefined;
};

// Blend factor for color/alpha blend equations.
enum class BlendFactor : std::uint8_t {
    Zero,
    One,
    SrcAlpha,
    OneMinusSrcAlpha,
    DstAlpha,
    OneMinusDstAlpha,
    SrcColor,
    OneMinusSrcColor,
    DstColor,
    OneMinusDstColor,
};

// Blend operation for color/alpha blend equations.
enum class BlendOp : std::uint8_t {
    Add,
    Subtract,
    ReverseSubtract,
    Min,
    Max,
};

// Per-attachment color blend state.
// Default: blendEnable = false (no blending, same behavior as before this field was added).
struct ColorBlendState {
    bool blendEnable = false;
    BlendFactor srcColorBlendFactor = BlendFactor::One;
    BlendFactor dstColorBlendFactor = BlendFactor::Zero;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendFactor srcAlphaBlendFactor = BlendFactor::One;
    BlendFactor dstAlphaBlendFactor = BlendFactor::Zero;
    BlendOp alphaBlendOp = BlendOp::Add;

    // Standard alpha blend preset:
    //   srcColor = SrcAlpha, dstColor = OneMinusSrcAlpha, colorOp = Add
    //   srcAlpha = One,      dstAlpha = OneMinusSrcAlpha, alphaOp  = Add
    [[nodiscard]] static constexpr ColorBlendState AlphaBlend() noexcept {
        ColorBlendState state;
        state.blendEnable = true;
        state.srcColorBlendFactor = BlendFactor::SrcAlpha;
        state.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        state.colorBlendOp = BlendOp::Add;
        state.srcAlphaBlendFactor = BlendFactor::One;
        state.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
        state.alphaBlendOp = BlendOp::Add;
        return state;
    }
};

enum class FillMode : std::uint8_t { Solid, Wireframe };
enum class CullMode : std::uint8_t { None, Front, Back };
enum class FrontFace : std::uint8_t { CounterClockwise, Clockwise };

struct GraphicsPipelineDesc {
    ShaderHandle vertexShader{};
    ShaderHandle fragmentShader{};
    PipelineHandle pipelineLayout{};
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers{};
    DepthStencilState depthStencil{};
    // Color blend state for the single color attachment.
    // Default: blendEnable = false (preserves existing pipeline behavior).
    ColorBlendState colorBlend{};
    FillMode fillMode = FillMode::Solid;
    CullMode cullMode = CullMode::None;
    FrontFace frontFace = FrontFace::CounterClockwise;
    const char* debugName = nullptr;
    detail::PipelineCreationMode creationMode = detail::PipelineCreationMode::Demand;
};

[[nodiscard]] constexpr auto VertexFormatByteSize(VertexFormat format) noexcept -> std::uint32_t {
    switch (format) {
    case VertexFormat::Float32:
    case VertexFormat::UInt32:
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
    if (desc.binding >= kVertexBufferSlots || (desc.stepMode != VertexStepMode::PerVertex &&
                                               desc.stepMode != VertexStepMode::PerInstance))
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid vertex buffer slot or step mode",
                                 ErrorSubsystem::Rendering);
    if (desc.stride == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VertexBufferLayoutDesc: stride must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (const auto& attr : desc.attributes) {
        if (attr.format == VertexFormat::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "VertexBufferLayoutDesc: attribute format must not be Undefined",
                duct::ErrorSubsystem::Rendering);
        }
        if (attr.offset >= desc.stride) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "VertexBufferLayoutDesc: attribute offset >= stride",
                                     duct::ErrorSubsystem::Rendering);
        }
        const auto byteSize = VertexFormatByteSize(attr.format);
        if (byteSize > desc.stride - attr.offset) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "VertexBufferLayoutDesc: attribute extends past stride",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    // Check for duplicate locations
    for (std::size_t i = 0; i < desc.attributes.size(); ++i) {
        for (std::size_t j = i + 1; j < desc.attributes.size(); ++j) {
            if (desc.attributes[i].location == desc.attributes[j].location) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "VertexBufferLayoutDesc: duplicate attribute location",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
    }
    return Result<void>::Ok();
}

// Validate graphics pipeline descriptor.
[[nodiscard]] inline auto Validate(const GraphicsPipelineDesc& desc) -> Result<void> {
    if (desc.fillMode != FillMode::Solid && desc.fillMode != FillMode::Wireframe) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: fillMode is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!desc.vertexShader.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: vertexShader handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.colorAttachmentFormat != Format::Undefined && !desc.fragmentShader.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: fragmentShader handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!desc.pipelineLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: pipelineLayout handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.colorAttachmentFormat == Format::Undefined &&
        !IsDepthFormat(desc.depthStencil.depthAttachmentFormat)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "GraphicsPipelineDesc: requires a color or depth attachment format",
            duct::ErrorSubsystem::Rendering);
    }
    if (IsDepthFormat(desc.colorAttachmentFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: colorAttachmentFormat must be a color "
                                 "format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (FormatBlockLayout(desc.colorAttachmentFormat).compressed) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GraphicsPipelineDesc: BC color attachments are unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    std::uint32_t slots = 0;
    for (const auto& vb : desc.vertexBuffers) {
        auto vbResult = Validate(vb);
        if (vbResult.IsErr())
            return vbResult;
        const auto bit = 1U << vb.binding;
        if ((slots & bit) != 0)
            return Result<void>::Err(ErrorCode::InvalidData, "Duplicate vertex buffer slot",
                                     ErrorSubsystem::Rendering);
        slots |= bit;
    }
    // Depth-stencil state validation.
    if (desc.depthStencil.depthTestEnable || desc.depthStencil.depthWriteEnable) {
        if (!IsDepthFormat(desc.depthStencil.depthAttachmentFormat)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "GraphicsPipelineDesc: depthTestEnable/depthWriteEnable requires a depth "
                "depthAttachmentFormat",
                duct::ErrorSubsystem::Rendering);
        }
    }
    if (desc.depthStencil.depthAttachmentFormat != Format::Undefined) {
        if (!IsDepthFormat(desc.depthStencil.depthAttachmentFormat)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "GraphicsPipelineDesc: depthAttachmentFormat must be a depth format or Undefined",
                duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

// Validate pipeline layout descriptor, including push constant ranges.
[[nodiscard]] inline auto Validate(const PipelineLayoutDesc& desc) -> Result<void> {
    // Validate each push constant range.
    for (const auto& range : desc.pushConstantRanges) {
        if (range.stages == ShaderStageMask::None) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "PipelineLayoutDesc: push constant range stages must not be None",
                duct::ErrorSubsystem::Rendering);
        }
        if (range.size == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "PipelineLayoutDesc: push constant range size must be > 0",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (range.offset % 4 != 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "PipelineLayoutDesc: push constant range offset must be a multiple of 4",
                duct::ErrorSubsystem::Rendering);
        }
        if (range.size % 4 != 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "PipelineLayoutDesc: push constant range size must be a multiple of 4",
                duct::ErrorSubsystem::Rendering);
        }
        if (static_cast<std::uint64_t>(range.offset) + range.size >
            static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "PipelineLayoutDesc: push constant range overflows",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    // Check for overlapping ranges.
    for (std::size_t i = 0; i < desc.pushConstantRanges.size(); ++i) {
        const auto& a = desc.pushConstantRanges[i];
        const std::uint32_t aEnd = a.offset + a.size;
        for (std::size_t j = i + 1; j < desc.pushConstantRanges.size(); ++j) {
            const auto& b = desc.pushConstantRanges[j];
            const std::uint32_t bEnd = b.offset + b.size;
            if (a.offset < bEnd && b.offset < aEnd) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "PipelineLayoutDesc: push constant ranges must not overlap",
                    duct::ErrorSubsystem::Rendering);
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
