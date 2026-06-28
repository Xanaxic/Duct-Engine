#pragma once

#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::resource::detail {

static_assert(std::endian::native == std::endian::little,
              "Duct resource binary formats require little-endian platforms");

inline void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

inline void WriteU64LE(std::vector<std::byte>& out, std::uint64_t value) {
    WriteU32LE(out, static_cast<std::uint32_t>(value & 0xFFFF'FFFFULL));
    WriteU32LE(out, static_cast<std::uint32_t>((value >> 32U) & 0xFFFF'FFFFULL));
}

inline void WriteFloatLE(std::vector<std::byte>& out, float value) {
    WriteU32LE(out, std::bit_cast<std::uint32_t>(value));
}

inline void WriteFloat3LE(std::vector<std::byte>& out, const duct::math::float3& value) {
    WriteFloatLE(out, value.x);
    WriteFloatLE(out, value.y);
    WriteFloatLE(out, value.z);
}

inline void WriteFloat4LE(std::vector<std::byte>& out, const duct::math::float4& value) {
    WriteFloatLE(out, value.x);
    WriteFloatLE(out, value.y);
    WriteFloatLE(out, value.z);
    WriteFloatLE(out, value.w);
}

[[nodiscard]] inline auto ReadU32LE(const std::byte* data) noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8U) |
           (static_cast<std::uint32_t>(data[2]) << 16U) |
           (static_cast<std::uint32_t>(data[3]) << 24U);
}

[[nodiscard]] inline auto ReadU64LE(const std::byte* data) noexcept -> std::uint64_t {
    return static_cast<std::uint64_t>(ReadU32LE(data)) |
           (static_cast<std::uint64_t>(ReadU32LE(data + 4)) << 32U);
}

[[nodiscard]] inline auto ReadFloatLE(const std::byte* data) noexcept -> float {
    return std::bit_cast<float>(ReadU32LE(data));
}

[[nodiscard]] inline auto ReadFloat2LE(const std::byte* data) noexcept -> duct::math::float2 {
    return {ReadFloatLE(data), ReadFloatLE(data + 4)};
}

[[nodiscard]] inline auto ReadFloat3LE(const std::byte* data) noexcept -> duct::math::float3 {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8)};
}

[[nodiscard]] inline auto ReadFloat4LE(const std::byte* data) noexcept -> duct::math::float4 {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8),
            ReadFloatLE(data + 12)};
}

} // namespace duct::resource::detail
