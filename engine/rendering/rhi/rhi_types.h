#pragma once

#include "engine/core/image/texture_block_layout.h"

#include <cstdint>

namespace duct::rhi {

// Minimal RHI types — extended as needed.

struct ClearColor {
    float r = 0.05f;
    float g = 0.08f;
    float b = 0.12f;
    float a = 1.0f;

    auto operator==(const ClearColor&) const noexcept -> bool = default;
};

enum class GpuQueueClass : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

enum class Format : std::uint32_t {
    Undefined = 0,
    B8G8R8A8_UNorm,
    R8G8B8A8_UNorm,
    B8G8R8A8_SRGB,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    R16G16_SFloat,
    D32_SFloat,
    D16_UNorm,
    BC1_UNorm,
    BC1_SRGB,
    BC3_UNorm,
    BC3_SRGB,
    BC5_UNorm,
    BC7_UNorm,
    BC7_SRGB,
    BC6H_UFloat,
    R16_SFloat,
    R32_SFloat,
    R8_UNorm,
    R8_UInt,
    R32_UInt,
    R32G32B32A32_SFloat,
    R32G32_SFloat,
};

[[nodiscard]] constexpr auto FormatBlockLayout(Format format) noexcept -> core::TextureBlockLayout {
    switch (format) {
    case Format::BC1_UNorm:
    case Format::BC1_SRGB:
        return {true, 4, 4, 1, 8};
    case Format::BC3_UNorm:
    case Format::BC3_SRGB:
    case Format::BC5_UNorm:
    case Format::BC7_UNorm:
    case Format::BC7_SRGB:
    case Format::BC6H_UFloat:
        return {true, 4, 4, 1, 16};
    case Format::R32G32B32A32_SFloat:
        return {false, 1, 1, 1, 16};
    case Format::R16G16B16A16_SFloat:
    case Format::R32G32_SFloat:
        return {false, 1, 1, 1, 8};
    case Format::D16_UNorm:
    case Format::R16_SFloat:
        return {false, 1, 1, 1, 2};
    case Format::R8_UNorm:
    case Format::R8_UInt:
        return {false, 1, 1, 1, 1};
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
    case Format::D32_SFloat:
    case Format::R32_SFloat:
    case Format::R32_UInt:
        return {false, 1, 1, 1, 4};
    case Format::Undefined:
        return {};
    }
    return {};
}

[[nodiscard]] constexpr auto FormatName(Format format) noexcept -> const char* {
    switch (format) {
    case Format::Undefined:
        return "Undefined";
    case Format::B8G8R8A8_UNorm:
        return "B8G8R8A8_UNorm";
    case Format::R8G8B8A8_UNorm:
        return "R8G8B8A8_UNorm";
    case Format::B8G8R8A8_SRGB:
        return "B8G8R8A8_SRGB";
    case Format::R8G8B8A8_SRGB:
        return "R8G8B8A8_SRGB";
    case Format::R32G32B32A32_SFloat:
        return "R32G32B32A32_SFloat";
    case Format::R32G32_SFloat:
        return "R32G32_SFloat";
    case Format::R16G16B16A16_SFloat:
        return "R16G16B16A16_SFloat";
    case Format::R16G16_SFloat:
        return "R16G16_SFloat";
    case Format::D32_SFloat:
        return "D32_SFloat";
    case Format::R16_SFloat:
        return "R16_SFloat";
    case Format::R32_SFloat:
        return "R32_SFloat";
    case Format::R8_UNorm:
        return "R8_UNorm";
    case Format::R8_UInt:
        return "R8_UInt";
    case Format::R32_UInt:
        return "R32_UInt";
    case Format::D16_UNorm:
        return "D16_UNorm";
    case Format::BC1_UNorm:
        return "BC1_UNorm";
    case Format::BC1_SRGB:
        return "BC1_SRGB";
    case Format::BC3_UNorm:
        return "BC3_UNorm";
    case Format::BC3_SRGB:
        return "BC3_SRGB";
    case Format::BC5_UNorm:
        return "BC5_UNorm";
    case Format::BC7_UNorm:
        return "BC7_UNorm";
    case Format::BC7_SRGB:
        return "BC7_SRGB";
    case Format::BC6H_UFloat:
        return "BC6H_UFloat";
    }
    return "Undefined";
}

// Depth-only formats (no stencil aspect). They share the RHI depth attachment path.
[[nodiscard]] constexpr auto IsDepthFormat(Format format) noexcept -> bool {
    return format == Format::D32_SFloat || format == Format::D16_UNorm;
}

enum class PresentMode : std::uint8_t {
    Immediate,
    Fifo,
    Mailbox,
    Adaptive,
};

// Vertex attribute format — kept separate from Format (texture/render-target format)
// to avoid semantic confusion.
enum class VertexFormat : std::uint8_t {
    Undefined,
    Float32,
    Float32x2,
    Float32x3,
    Float32x4,
    UInt32 = 5,
};

enum class PrimitiveTopology : std::uint8_t {
    TriangleList,
    LineList,
};

enum class LoadOp : std::uint8_t {
    Load,
    Clear,
    DontCare,
};

enum class StoreOp : std::uint8_t {
    Store,
    DontCare,
    // No store access; preserves contents only when the attachment is not written.
    None,
};

enum class ShaderStage : std::uint8_t {
    Vertex,
    Fragment,
    Compute,
};

// Comparison function used by samplers and depth testing.
enum class CompareOp : std::uint8_t {
    Never,
    Less,
    Equal,
    LessOrEqual,
    Greater,
    NotEqual,
    GreaterOrEqual,
    Always,
};

} // namespace duct::rhi
