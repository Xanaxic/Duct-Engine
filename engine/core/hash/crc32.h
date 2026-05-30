#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::core {

// CRC-32/ISO-HDLC (polynomial 0xEDB88320, reflected input/output, init 0xFFFFFFFF, final XOR
// 0xFFFFFFFF). This is the same variant used by zlib, gzip, and PNG. The table is generated at
// compile time so there is no runtime initialisation cost.
//
// Stability contract: the polynomial and algorithm are fixed. Changing either is a binary format
// break and requires bumping kBinaryFormatVersion.

namespace detail {

// Generate the 256-entry CRC32 lookup table at compile time.
struct Crc32Table {
    std::uint32_t data[256]{};

    constexpr Crc32Table() noexcept {
        constexpr std::uint32_t kPoly = 0xEDB88320U;
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t crc = i;
            for (int bit = 0; bit < 8; ++bit) {
                if (crc & 1U) {
                    crc = (crc >> 1) ^ kPoly;
                } else {
                    crc >>= 1;
                }
            }
            data[i] = crc;
        }
    }
};

inline constexpr Crc32Table kCrc32Table{};

} // namespace detail

// Compute CRC-32/ISO-HDLC over [data, data+size).
// Returns the 32-bit checksum. Suitable for binary format integrity checks.
[[nodiscard]] inline constexpr auto Crc32(const std::byte* data, std::size_t size) noexcept
    -> std::uint32_t {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        const auto byte = static_cast<std::uint8_t>(data[i]);
        crc = (crc >> 8) ^ detail::kCrc32Table.data[(crc ^ byte) & 0xFFU];
    }
    return crc ^ 0xFFFFFFFFU;
}

// Span overload for convenience.
[[nodiscard]] inline constexpr auto Crc32(std::span<const std::byte> data) noexcept
    -> std::uint32_t {
    return Crc32(data.data(), data.size());
}

} // namespace duct::core
