#pragma once

#include <cstdint>

namespace duct::rhi {

// Minimal RHI types — extended as needed.

struct ClearColor {
    float r = 0.05f;
    float g = 0.08f;
    float b = 0.12f;
    float a = 1.0f;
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
};

// Depth-only formats (no stencil aspect). They share the RHI depth attachment path.
[[nodiscard]] constexpr auto IsDepthFormat(Format format) noexcept -> bool {
    return format == Format::D32_SFloat || format == Format::D16_UNorm;
}

enum class PresentMode : std::uint8_t {
    Immediate,
    Fifo,
    Mailbox,
};

// Vertex attribute format — kept separate from Format (texture/render-target format)
// to avoid semantic confusion.
enum class VertexFormat : std::uint8_t {
    Undefined,
    Float32,
    Float32x2,
    Float32x3,
    Float32x4,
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
