#pragma once

#include <cstdint>

namespace duct {
namespace rhi {

// Phase 0 minimal types — extended in later phases.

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
};

enum class PresentMode : std::uint8_t {
    Immediate,
    Fifo,
    Mailbox,
};

} // namespace rhi
} // namespace duct
